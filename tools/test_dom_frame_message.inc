/* F.5, POSTING BETWEEN WINDOWS (libdom/message.c; IFRAME.md § The cluster
 * and the window proxy, postMessage): three windows of two origins, a
 * parent A (authority-a), a same-origin child C and a cross-origin child B
 * (authority-b), with two opaque siblings D and E (one token in mode 0, two
 * in mode 1), published through the private context seam the WindowProxy
 * cases use. Each window keeps what it hears in `heard`. */

/* A script in a block of its own, so each case's names are its own. */
static bool fm_script(os64_js_realm_t *realm, const char *body, const char *name)
{
    static char source[8192];
    int n = snprintf(source, sizeof(source), "{%s}", body);
    check(n > 0 && (size_t)n < sizeof(source), "frame messages: script fits");
    return realm_script(realm, source, name);
}

static bool fm_fire(os64_dom_t *binding)
{
    os64_js_outcome_t out;
    bool ran = os64_dom_message_fire(binding, &out);
    check(out.status == OS64_JS_OK, "frame messages: delivery outcome");
    return ran;
}

/* Every task `binding` has, run: how many were heard (a fire that drops
 * every message it meets answers false). */
static unsigned fm_drain(os64_dom_t *binding)
{
    unsigned heard = 0;
    while (fm_fire(binding)) heard++;
    return heard;
}

/* Nothing of a message is left on `binding`: its queue empty and the
 * sources its messages held released. */
static bool fm_empty(const os64_dom_t *binding)
{
    return os64_dom_message_next(binding) == UINT64_MAX && binding->messages_held == 0 && binding->messages == NULL;
}

static bool fm_open(CeFixture *f, int policy, unsigned mode, DBrowsingContext **c)
{
    if (!authority_open(f, policy, mode)) return false;
    os64_js_outcome_t out;
    /* The children in frames[] order: C, B, D, E. */
    static const unsigned order[5] = {0, 2, 1, 3, 4};
    static const char *const names[5] = {"parent", "same", "cross", "opaque-d", "opaque-e"};
    for (unsigned i = 0; i < 5; i++) {
        unsigned k = order[i];
        c[k] = d_browsing_context_create(f->cluster, i ? c[0] : NULL, f->bindings[k], names[i], &out);
        if (!c[k]) return false;
    }
    for (unsigned i = 0; i < 5; i++) {
        JSValue global = JS_GetGlobalObject(ce_contexts[i]);
        for (unsigned j = 0; j < 5; j++) {
            char name[] = {'P', (char)('A' + j), 0};
            check(JS_SetPropertyStr(ce_contexts[i], global, name, d_window_proxy(ce_contexts[i], c[j])) >= 0,
                  "frame messages: trusted proxy exchange");
        }
        JS_FreeValue(ce_contexts[i], global);
        fm_script(ce_realms[i],
            "globalThis.heard=[];onmessage=e=>heard.push({type:e.type,data:e.data,origin:e.origin,"
            "source:e.source,last:e.lastEventId,ports:e.ports.length});"
            "onmessageerror=e=>heard.push({type:e.type,data:e.data,origin:e.origin,source:e.source});",
            "frame messages: listeners");
    }
    return true;
}

/* The poster, its origin and its proxy as source, both ways and between
 * siblings; the reply through event.source. */
static void fm_routing_cases(CeFixture *f)
{
    os64_dom_t **b = f->bindings;
    fm_script(ce_realms[0],
        "assert(PA[0]===PC&&PA[1]===PB);"
        "assert(PC.postMessage({n:1},'*')===undefined);PB.postMessage('to-b','*');",
        "frame messages: the parent posts to each child");
    check(b[0]->messages == NULL && b[2]->messages_held == 1 && b[1]->messages_held == 1,
          "frame messages: each message waits on its target's queue");
    check(fm_fire(b[2]) && fm_fire(b[1]), "frame messages: each child's task runs");
    fm_script(ce_realms[2],
        "const m=heard.pop();assert(m.type==='message'&&m.data.n===1&&m.origin==='https://authority-a.test');"
        "assert(m.source===parent&&m.source===PA&&m.source!==PC&&m.last===''&&m.ports===0);"
        "assert(Object.getPrototypeOf(m.data)===Object.prototype,'read in the child realm');"
        "m.source.postMessage('reply-c','*');",
        "frame messages: the same-origin child hears its parent and answers through event.source");
    fm_script(ce_realms[1],
        "const m=heard.pop();assert(m.data==='to-b'&&m.origin==='https://authority-a.test');"
        "assert(m.source===parent&&m.source===PA);m.source.postMessage('reply-b','*');",
        "frame messages: the cross-origin child hears its parent and answers through event.source");
    check(fm_fire(b[0]) && fm_fire(b[0]) && fm_empty(b[0]), "frame messages: both replies arrive");
    fm_script(ce_realms[0],
        "const [c,x]=heard.splice(0);"
        "assert(c.data==='reply-c'&&c.origin==='https://authority-a.test'&&c.source===PC&&c.source===PA[0]);"
        "assert(x.data==='reply-b'&&x.origin==='https://authority-b.test'&&x.source===PB&&x.source===PA[1]);",
        "frame messages: the parent hears each child as its frames[i]");
    fm_script(ce_realms[1], "parent.frames[0].postMessage('b-to-c','*');",
        "frame messages: a child posts to its sibling through parent.frames");
    check(fm_fire(b[2]), "frame messages: the sibling's task runs");
    fm_script(ce_realms[2],
        "const m=heard.pop();assert(m.data==='b-to-c'&&m.origin==='https://authority-b.test');"
        "assert(m.source===parent[1]&&m.source===PB);parent[1].postMessage('c-to-b','*');",
        "frame messages: the sibling hears the cross-origin child as parent[1] and answers");
    check(fm_fire(b[1]), "frame messages: the answer's task runs");
    fm_script(ce_realms[1],
        "const m=heard.pop();assert(m.data==='c-to-b'&&m.origin==='https://authority-a.test'&&m.source===parent[0]&&m.source===PC);",
        "frame messages: the cross-origin child hears its sibling as parent[0]");
    /* Posting to oneself, origin-bearing and published: the source is the
     * window's own proxy, the origin its own. */
    fm_script(ce_realms[0], "postMessage('self','/');", "frame messages: a window posts to itself");
    check(fm_fire(b[0]), "frame messages: the window's own task runs");
    fm_script(ce_realms[0],
        "const m=heard.pop();assert(m.data==='self'&&m.origin==='https://authority-a.test'&&m.source===PA);",
        "frame messages: a message to oneself has one's own proxy as source");
    /* A borrowed method: C's script calls B's postMessage on A. The poster
     * is C, whose script is running, neither B, whose method it is, nor A. */
    fm_script(ce_realms[2], "Reflect.apply(B.postMessage,A,['borrowed','*']);",
        "frame messages: a borrowed method posts");
    check(fm_fire(b[0]), "frame messages: the borrowed post's task runs");
    fm_script(ce_realms[0],
        "const m=heard.pop();assert(m.data==='borrowed'&&m.origin==='https://authority-a.test'&&m.source===PC);",
        "frame messages: the incumbent is the poster, not the method's window");
    /* '/' is the poster's origin, not the current realm's: C borrows B's
     * method (current authority-b, poster authority-a) and B borrows C's
     * (current authority-a, poster authority-b), each posting to A. */
    fm_script(ce_realms[2], "Reflect.apply(B.postMessage,A,['slash-from-c','/']);",
        "frame messages: '/' through a method of another origin than the poster's");
    fm_script(ce_realms[1], "Reflect.apply(C.postMessage,A,['slash-from-b','/']);",
        "frame messages: '/' from a poster of another origin than the method's");
    check(b[0]->messages_held == 2 && fm_drain(b[0]) == 1 && fm_empty(b[0]),
          "frame messages: '/' is judged by the poster's origin");
    fm_script(ce_realms[0],
        "const m=heard.splice(0);assert(m.length===1&&m[0].data==='slash-from-c'&&m[0].source===PC,m.map(x=>x.data).join());",
        "frame messages: only the poster of the target's origin was heard");
}

/* targetOrigin judged at delivery, by token for opaque origins. */
static void fm_target_origin_cases(CeFixture *f, unsigned mode)
{
    os64_dom_t **b = f->bindings;
    fm_script(ce_realms[0],
        "PB.postMessage('wrong','https://authority-a.test');PB.postMessage('right','https://authority-b.test/any/path');"
        "PB.postMessage('mine','/');PC.postMessage('mine','/');"
        "let e;try{PB.postMessage('bad','http://[')}catch(x){e=x}assert(e&&e.name==='SyntaxError');",
        "frame messages: targetOrigin posts");
    check(b[1]->messages_held == 3, "frame messages: the refused URL queued nothing");
    check(fm_drain(b[1]) == 1 && fm_empty(b[1]),
          "frame messages: a wrong and a foreign '/' targetOrigin drop, the right one delivers");
    check(fm_drain(b[2]) == 1 && fm_empty(b[2]), "frame messages: '/' delivers to the same origin");
    fm_script(ce_realms[1],
        "const m=heard.splice(0);assert(m.length===1&&m[0].data==='right',m.map(x=>x.data).join());",
        "frame messages: only the right origin was heard");
    fm_script(ce_realms[2], "const m=heard.splice(0);assert(m.length===1&&m[0].data==='mine');",
        "frame messages: the same-origin '/' was heard");
    fm_script(ce_realms[3],
        "PE.postMessage('slash','/');PE.postMessage('star','*');PE.postMessage('data','data:text/plain,x');"
        "PD.postMessage('own','/');",
        "frame messages: opaque posts");
    check(fm_drain(b[4]) == (mode == 0 ? 2u : 1u) && fm_empty(b[4]) && fm_drain(b[3]) == 1 && fm_empty(b[3]),
          "frame messages: opaque tasks run");
    fm_script(ce_realms[4],
        mode == 0 ? "const m=heard.splice(0);assert(m.map(x=>x.data).join()==='slash,star'&&m[0].origin==='null'&&m[0].source===PD);"
                  : "const m=heard.splice(0);assert(m.map(x=>x.data).join()==='star'&&m[0].origin==='null'&&m[0].source===PD);",
        mode == 0 ? "frame messages: one opaque token matches itself"
                  : "frame messages: two opaque origins never match, though both serialize 'null'");
    fm_script(ce_realms[3], "const m=heard.splice(0);assert(m.length===1&&m[0].data==='own');",
        "frame messages: an opaque '/' matches its own window");
}

/* The clone across realms: a transferred buffer, a closed port refused, and an
 * unserializable message, whose DataCloneError is of the realm of the
 * function that was called (WebIDL runs an operation in its function's
 * realm; Firefox 161 throws the frame's for a parent's same-origin
 * w.postMessage(fn, '*')): the same-origin method's own, and the caller's
 * through the cross-origin proxy, whose copy is made for the caller. */
static void fm_clone_cases(CeFixture *f)
{
    os64_dom_t **b = f->bindings;
    fm_script(ce_realms[0],
        "const buf=new ArrayBuffer(8);new Uint8Array(buf)[3]=7;PB.postMessage({buf},'*',[buf]);assert(buf.byteLength===0);"
        "const ch=new MessageChannel(),kept=new ArrayBuffer(4);let e;ch.port1.close();"
        "try{PB.postMessage(kept,'*',[kept,ch.port1])}catch(x){e=x}assert(e&&e.name==='DataCloneError'&&kept.byteLength===4);"
        "e=null;try{PC.postMessage(()=>1,'*')}catch(x){e=x}"
        "assert(e&&e.name==='DataCloneError'&&e instanceof PC.DOMException&&!(e instanceof DOMException),"
        "'same origin: thrown in the method\\'s realm');"
        "e=null;try{PB.postMessage(()=>1,'*')}catch(x){e=x}"
        "assert(e&&e.name==='DataCloneError'&&e instanceof DOMException,'across origins: thrown in the caller');",
        "frame messages: transfer, a closed port refused, and an unserializable message");
    check(b[1]->messages_held == 1 && b[2]->messages == NULL, "frame messages: only the transfer was queued");
    check(fm_fire(b[1]) && fm_empty(b[1]), "frame messages: the transfer's task runs");
    fm_script(ce_realms[1],
        "const m=heard.pop();assert(m.data.buf instanceof ArrayBuffer&&m.data.buf.byteLength===8&&new Uint8Array(m.data.buf)[3]===7);",
        "frame messages: the buffer arrives whole in the other realm");
    /* A's own values written by another realm's method: same-origin C's own
     * postMessage (current C) and cross-origin B's proxy. The writer knows
     * each by its engine class, so each arrives as what it was. */
    fm_script(ce_realms[0],
        "const v=()=>({map:new Map([[1,'one']]),set:new Set(['s']),re:/x+/gi,date:new Date(5),"
        "buf:new ArrayBuffer(4),u16:new Uint16Array([1,2]),view:new DataView(new ArrayBuffer(3)),"
        "blob:new Blob(['hi'],{type:'text/plain'}),err:new RangeError('r'),num:new Number(3)});"
        "C.postMessage(v(),'*');PB.postMessage(v(),'*');",
        "frame messages: the parent's own values through another realm's method");
    check(fm_fire(b[2]) && fm_empty(b[2]) && fm_fire(b[1]) && fm_empty(b[1]), "frame messages: both tasks run");
    for (unsigned k = 1; k <= 2; k++)
        fm_script(ce_realms[k],
            "const d=heard.pop().data;"
            "assert(d.map instanceof Map&&d.map.get(1)==='one','map');assert(d.set instanceof Set&&d.set.has('s'),'set');"
            "assert(d.re instanceof RegExp&&d.re.source==='x+'&&d.re.flags==='gi','regexp');"
            "assert(d.date instanceof Date&&+d.date===5,'date');"
            "assert(d.buf instanceof ArrayBuffer&&d.buf.byteLength===4,'buffer');"
            "assert(d.u16 instanceof Uint16Array&&d.u16[1]===2,'typed array');"
            "assert(d.view instanceof DataView&&d.view.byteLength===3,'data view');"
            "assert(d.blob instanceof Blob&&d.blob.size===2&&d.blob.type==='text/plain','blob');"
            "assert(d.err instanceof RangeError&&d.err.message==='r','error');"
            "assert(d.num instanceof Number&&+d.num===3,'number');",
            k == 1 ? "frame messages: through the cross-origin proxy each value arrives as what it was"
                   : "frame messages: through the same-origin window's own method each value arrives as what it was");
}

static void fm_lifecycle_cases(int policy)
{
    os64_js_outcome_t out;
    /* The target's document is replaced before the task: nobody hears it,
     * and the target's departure releases it. */
    for (unsigned scene = 0; scene < 8; scene++) {
        CeFixture f;
        DBrowsingContext *c[5];
        if (!fm_open(&f, policy, 0, c)) { check(false, "frame messages: lifecycle fixture"); ce_close(&f); continue; }
        os64_dom_t **b = f.bindings;
        if (scene == 0) {
            fm_script(ce_realms[0], "PB.postMessage('before','*')", "frame lifecycle: post before replacement");
            os64_dom_child_t next = location_candidate(&f, 1, "https://authority-b.test/next");
            check(next.binding && d_browsing_context_replace(c[1], d_browsing_context_generation(c[1]), next.binding, &out) == OS64_JS_OK,
                  "frame lifecycle: the target's document is replaced");
            check(!fm_fire(b[1]) && os64_dom_message_next(b[1]) == UINT64_MAX && b[1]->messages_held == 1,
                  "frame lifecycle: a replaced target runs no task");
            check(!fm_fire(next.binding) && fm_empty(next.binding), "frame lifecycle: its successor was posted nothing");
            check(os64_dom_depart_finish(b[1], &out) == OS64_JS_OK && fm_empty(b[1]),
                  "frame lifecycle: departure releases the message");
            fm_script(ce_realms[0], "PB.postMessage('after','*')", "frame lifecycle: post after replacement");
            check(next.binding->messages_held == 1, "frame lifecycle: the proxy posts to its current document");
            fm_drain(next.binding);
            check(fm_empty(next.binding), "frame lifecycle: which runs the task and keeps nothing");
        } else if (scene == 1) {
            fm_script(ce_realms[0], "PC.postMessage('before','*')", "frame lifecycle: post before discard");
            check(d_browsing_context_discard(c[2], d_browsing_context_generation(c[2]), &out) == OS64_JS_OK,
                  "frame lifecycle: the target's context is discarded");
            check(!fm_fire(b[2]) && b[2]->messages_held == 1, "frame lifecycle: a discarded target runs no task");
            check(os64_dom_depart_finish(b[2], &out) == OS64_JS_OK && fm_empty(b[2]),
                  "frame lifecycle: departure releases the message");
            fm_script(ce_realms[0],
                "let ran=0;const buf=new ArrayBuffer(2);"
                "assert(PC.postMessage({get v(){ran++;return 1}},'*',[buf])===undefined&&ran===0&&buf.byteLength===2);"
                "assert(PC.postMessage(1,{get targetOrigin(){ran++;return '*'}})===undefined&&ran===0,'nor reads its options');"
                "assert(PB.postMessage('live','*')===undefined);",
                "frame lifecycle: a post to a departed window returns quietly, reading, serializing and detaching nothing");
            check(fm_empty(b[2]) && b[1]->messages_held == 1, "frame lifecycle: and queues nothing");
        } else if (scene == 2) {
            fm_script(ce_realms[1], "PA.postMessage('from-b','*')", "frame lifecycle: the poster posts");
            os64_dom_child_t next = location_candidate(&f, 0, "https://authority-a.test/next");
            check(next.binding && d_browsing_context_replace(c[1], d_browsing_context_generation(c[1]), next.binding, &out) == OS64_JS_OK &&
                  os64_dom_depart_finish(b[1], &out) == OS64_JS_OK, "frame lifecycle: the poster's document departs");
            check(fm_fire(b[0]) && fm_empty(b[0]), "frame lifecycle: the message is delivered all the same");
            fm_script(ce_realms[0],
                "const m=heard.pop();assert(m.data==='from-b'&&m.origin==='https://authority-b.test'&&m.source===PB&&PA[1]===PB);",
                "frame lifecycle: the origin is the poster's, the source its context's proxy");
        } else if (scene == 3) {
            fm_script(ce_realms[1], "PA.postMessage('from-b','*')", "frame lifecycle: the cross-origin poster posts");
            fm_script(ce_realms[2], "PA.postMessage('from-c','*')", "frame lifecycle: the same-origin poster posts");
            check(d_browsing_context_discard(c[1], d_browsing_context_generation(c[1]), &out) == OS64_JS_OK &&
                  d_browsing_context_discard(c[2], d_browsing_context_generation(c[2]), &out) == OS64_JS_OK &&
                  os64_dom_depart_finish(b[1], &out) == OS64_JS_OK && os64_dom_depart_finish(b[2], &out) == OS64_JS_OK,
                  "frame lifecycle: both posters' contexts are discarded");
            check(fm_fire(b[0]) && fm_fire(b[0]) && fm_empty(b[0]), "frame lifecycle: both messages are delivered");
            fm_script(ce_realms[0],
                "const [x,s]=heard.splice(0);assert(x.source===PB&&s.source===PC&&PA.length===2);"
                "assert(x.source.postMessage('back','*')===undefined&&s.source.postMessage('back','*')===undefined);",
                "frame lifecycle: a discarded poster's source can be read and answered quietly");
            check(fm_empty(b[1]) && fm_empty(b[2]), "frame lifecycle: the answers went nowhere");
        } else if (scene == 4) {
            fm_script(ce_realms[1], "onmessage=null;onmessageerror=null;", "frame lifecycle: nobody listens");
            fm_script(ce_realms[0], "PB.postMessage('unheard','*')", "frame lifecycle: post to nobody");
            check(b[1]->messages_held == 1, "frame lifecycle: the unheard message is queued");
            fm_drain(b[1]);
            check(fm_empty(b[1]), "frame lifecycle: an unheard message is released");
            fm_script(ce_realms[1], "assert(heard.length===0)", "frame lifecycle: and nobody heard it");
        } else if (scene == 6) {
            /* The method's own window retires while its targetOrigin is
             * read: the writer is held to the poster's rule and refuses,
             * though poster and target live. */
            fm_script(ce_realms[2],
                "let e,kept=new ArrayBuffer(2);"
                "try{Reflect.apply(B.postMessage,A,['x',{transfer:[kept],get targetOrigin(){retireB();return '*'}}])}catch(x){e=x}"
                "assert(e&&e.name==='InvalidStateError'&&kept.byteLength===2);",
                "frame lifecycle: the method's window retires while the post is converted");
            check(fm_empty(b[0]), "frame lifecycle: and nothing was queued");
            /* The poster retires while the message is written through a
             * method whose window lives: a retired poster posts, as Chrome
             * 159's removed and navigated-away frames' code does (kit
             * chrome_f36_retired.txt, `rt_a removed pm t`), its transfer
             * list going with the message. One already retired when it
             * posts is found as the poster all the same. */
            fm_script(ce_realms[2],
                "let kept=new ArrayBuffer(2);"
                "assert(Reflect.apply(D.postMessage,A,[{get v(){retireC();return 1}},'*',[kept]])===undefined);"
                "assert(kept.byteLength===0,'the transfer list went with it');"
                "assert(Reflect.apply(D.postMessage,A,['again','*'])===undefined,'posts once retired');",
                "frame lifecycle: the poster retires while its message is written");
            check(b[0]->messages_held == 2, "frame lifecycle: and both were queued");
            fm_drain(b[0]);
        } else if (scene == 7) {
            /* A kept method of a window that has retired: called on a live
             * target it refuses before converting anything; called on its
             * own window, which is no longer active, it answers nothing. */
            fm_script(ce_realms[0],
                "const kept=B.postMessage;retireB();let ran=0,e,buf=new ArrayBuffer(2);"
                "try{Reflect.apply(kept,C,[{get v(){ran++;return 1}},{transfer:[buf],get targetOrigin(){ran++;return '*'}}])}catch(x){e=x}"
                "assert(e&&e.name==='InvalidStateError'&&ran===0&&buf.byteLength===2,'on a live target');"
                "assert(Reflect.apply(kept,B,['own','*',[buf]])===undefined&&buf.byteLength===2,'on its own window');",
                "frame lifecycle: a retired window's kept method");
            check(fm_empty(b[2]) && fm_empty(b[1]), "frame lifecycle: and neither was queued");
        } else {
            /* A target that retires while the message is written: the post
             * returns quietly and detaches nothing. A poster that so retires
             * posting across origins refuses: the method it calls is the
             * cross-origin wrapper made in its own realm, which writes the
             * message (the current realm), and a writer whose document left
             * refuses. */
            fm_script(ce_realms[0],
                "const buf=new ArrayBuffer(2);"
                "assert(PB.postMessage({get v(){retireB();return 1}},'*',[buf])===undefined&&buf.byteLength===2);"
                "let e,kept=new ArrayBuffer(2);try{PE.postMessage({get v(){retireA();return 1}},'*',[kept])}catch(x){e=x}"
                "assert(e&&e.name==='InvalidStateError'&&kept.byteLength===2);",
                "frame lifecycle: retirement while the message is written");
            check(fm_empty(b[1]) && fm_empty(b[4]), "frame lifecycle: neither was queued");
        }
        ce_close(&f);
    }
}

/* A poster with origin settings and no browsing context has no WindowProxy
 * to be a source: posting to another window, or to itself, refuses before
 * anything is read, written or detached, and its raw global reaches nobody. */
static void fm_contextless_cases(int policy)
{
    CeFixture f;
    os64_js_outcome_t out;
    if (!authority_open(&f, policy, 0)) { check(false, "frame contextless: fixture"); ce_close(&f); return; }
    DBrowsingContext *parent = d_browsing_context_create(f.cluster, NULL, f.bindings[0], "parent", &out);
    check(parent != NULL, "frame contextless: only the parent has a context");
    if (parent != NULL) {
        JSValue global = JS_GetGlobalObject(ce_contexts[4]);
        check(JS_SetPropertyStr(ce_contexts[4], global, "PA", d_window_proxy(ce_contexts[4], parent)) >= 0,
              "frame contextless: the parent's proxy handed over");
        JS_FreeValue(ce_contexts[4], global);
        fm_script(ce_realms[4],
            "let ran=0,e,kept=new ArrayBuffer(2);"
            "try{PA.postMessage({get v(){ran++;return 1}},'*',[kept])}catch(x){e=x}"
            "assert(e&&e.name==='InvalidStateError'&&ran===0&&kept.byteLength===2,'to another window');"
            "e=null;try{postMessage({get v(){ran++;return 1}},'*',[kept])}catch(x){e=x}"
            "assert(e&&e.name==='InvalidStateError'&&ran===0&&kept.byteLength===2,'to itself');",
            "frame contextless: a poster without a context refuses");
        check(fm_empty(f.bindings[0]) && fm_empty(f.bindings[4]), "frame contextless: nothing was queued");
    }
    ce_close(&f);
}

static void dom_frame_message_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++)
    for (unsigned mode = 0; mode < 2; mode++) {
        CeFixture f;
        DBrowsingContext *c[5];
        if (!fm_open(&f, policy, mode, c)) { check(false, "frame messages: fixture"); ce_close(&f); continue; }
        if (mode == 0) {
            fm_routing_cases(&f);
            fm_clone_cases(&f);
        }
        fm_target_origin_cases(&f, mode);
        for (unsigned i = 0; i < 5; i++) check(fm_empty(f.bindings[i]), "frame messages: every queue drained");
        ce_close(&f);
    }
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        fm_lifecycle_cases(policy);
        fm_contextless_cases(policy);
    }
}
