/* F.18, A MESSAGEPORT MOVES THROUGH POSTMESSAGE (libdom/message.c § A PORT
 * MOVES, libdom/clone.c § TRANSFER; IFRAME.md § As built (F.18)).
 *
 * The cases inside one window run twice through one runner (PtWindow): on
 * a standalone binding, what a page has with frames off, and on a cluster
 * member, what it has with them on, since the two are torn down by
 * different doors. The cases between windows use the frame-message
 * fixture (fm_open): a parent A, a same-origin child C and a cross-origin
 * child B. Each case says what it holds the code to. */

#include <pthread.h>

#define PT_URL "https://example.test/dir/page.html"
/* How many ports deep the nest case chains, on a thread of its own with a
 * stack of PT_NEST_STACK: deep enough that giving the chain up recursively
 * overflows that stack under ASan, which a constant-depth give-up never
 * comes near. Measured: the recursive form takes 208 bytes of stack a port,
 * so 1 MiB is spent near 5,000 ports, and this is a fifth past that. A
 * small stack keeps the chain short, since the probe's ledger of binding
 * allocations (dom_host_free) costs a search a free. */
#define PT_NEST_STACK ((size_t)1 << 20)
#define PT_NEST_DEPTH 6000

typedef struct {
    const char *where;
    DomFixture *standalone;    /* or a member: */
    os64_js_realm_t *realm;
    os64_dom_t *binding;
    JSRuntime *rt;
} PtWindow;

static const char *pt_name(const PtWindow *w, const char *what)
{
    static char name[320];
    snprintf(name, sizeof(name), "port transfer (%s): %s", w->where, what);
    return name;
}

static bool pt_script(PtWindow *w, const char *body, const char *what)
{
    static char source[16384];
    int n = snprintf(source, sizeof(source), "%s{%s}", STORAGE_ASSERT, body);
    check(n > 0 && (size_t)n < sizeof(source), "port transfer: script fits");
    const char *name = pt_name(w, what);
    return w->standalone != NULL ? dom_script(w->standalone, source, name) != 0 : realm_script(w->realm, source, name);
}

static void pt_check(const PtWindow *w, bool ok, const char *what)
{
    check(ok, pt_name(w, what));
}

static bool pt_fire(PtWindow *w)
{
    os64_js_outcome_t out;
    bool ran = os64_dom_message_fire(w->binding, &out);
    pt_check(w, out.status == OS64_JS_OK, "a task's outcome");
    return ran;
}

static unsigned pt_drain(PtWindow *w)
{
    unsigned ran = 0;
    while (pt_fire(w)) ran++;
    return ran;
}

static int64_t pt_objects(JSRuntime *rt)
{
    JSMemoryUsage usage;
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &usage);
    return usage.obj_count;
}

/* Through the window door to itself: what was queued for the port and what
 * its partner posts meanwhile follow it, in order, to the port it arrives
 * as, which is the event's ports and the copy's both; the original is
 * inert; a collection while the port is in flight frees nothing held. */
static void pt_self_post(PtWindow *w)
{
    pt_script(w,
        "const c=new MessageChannel();globalThis.c=c;globalThis.got=[];"
        "c.port2.onmessage=e=>got.push('old:'+e.data);c.port1.onmessage=e=>got.push('p1:'+e.data);"
        "c.port1.postMessage('queued');"
        "onmessage=e=>{globalThis.ev=e};"
        "postMessage({p:c.port2},'*',[c.port2]);c.port1.postMessage('sent meanwhile');"
        "c.port2.postMessage('from the original');c.port2.start();c.port2.close();",
        "self-post: a started port with a message queued for it");
    JS_RunGC(w->rt);
    pt_check(w, pt_fire(w) && !pt_fire(w), "self-post: the window's message alone is queued");
    pt_script(w,
        "assert(ev.ports.length===1&&Object.isFrozen(ev.ports)&&ev.ports===ev.ports,'frozen ports');"
        "const p=ev.ports[0];globalThis.p=p;"
        "assert(p instanceof MessagePort&&p!==c.port2&&ev.data.p===p,'the copy names the arrived port');"
        "assert(got.length===0,'the arrived port has not started');"
        "p.onmessage=e=>got.push('new:'+e.data);",
        "self-post: the arrived port");
    pt_check(w, pt_drain(w) == 2, "self-post: the waiting messages run once it starts");
    pt_script(w,
        "assert(got.join()==='new:queued,new:sent meanwhile',got.join());got.length=0;"
        "p.postMessage('back');c.port2.postMessage('nothing');",
        "self-post: they follow it in order, and nothing reached the original");
    pt_check(w, pt_drain(w) == 1, "self-post: the arrived port posts to the partner");
    pt_script(w, "assert(got.join()==='p1:back',got.join());", "self-post: entangled with the partner");
}

/* Through the port door: a port carrying a port, which keeps what was sent
 * to it before it moved and while it was in flight. */
static void pt_port_carries_port(PtWindow *w)
{
    pt_script(w,
        "const a=new MessageChannel(),k=new MessageChannel();globalThis.k=k;globalThis.got=[];"
        "a.port2.onmessage=e=>{globalThis.arrived=e.ports[0];"
        "got.push('a:'+e.data.n+':'+(e.data.p===e.ports[0])+':'+(e.source===null)+':'+(e.origin===''));"
        "e.ports[0].onmessage=x=>got.push('k:'+x.data)};"
        "k.port2.postMessage('early');a.port1.postMessage({n:1,p:k.port1},[k.port1]);k.port2.postMessage('mid');",
        "port door: a port carrying a port");
    JS_RunGC(w->rt);
    pt_check(w, pt_drain(w) == 3, "port door: the carrier, then the carried port's two");
    pt_script(w,
        "assert(got.join()==='a:1:true:true:true,k:early,k:mid',got.join());got.length=0;"
        "k.port2.onmessage=x=>got.push('k2:'+x.data);arrived.postMessage('up');",
        "port door: in order");
    pt_check(w, pt_drain(w) == 1, "port door: the carried port answers");
    pt_script(w, "assert(got.join()==='k2:up',got.join());", "port door: entangled where it landed");
    pt_script(w,
        "const x=new MessageChannel(),y=new MessageChannel();x.port2.onmessage=e=>{globalThis.two=e};"
        "x.port1.postMessage({a:y.port1,b:y.port2},[y.port2,y.port1]);",
        "port door: a message carrying both ports of a channel");
    pt_check(w, pt_drain(w) == 1, "port door: the message carrying two ports");
    pt_script(w,
        "assert(two.ports.length===2&&two.ports[0]===two.data.b&&two.ports[1]===two.data.a,'in list order');"
        "const q=[];two.data.a.onmessage=m=>q.push(m.data);two.data.b.postMessage('to a');",
        "port door: the event's ports in the transfer list's order");
    pt_check(w, pt_drain(w) == 1, "port door: the two arrived ports are each other's partners");
}

/* Ship takes a started port's message out of the middle of the window's
 * queue: the queue's end moves back to the message before it, so a window
 * message posted after is heard after the first, and the port's message
 * waits where the port lands. */
static void pt_ship_mid_queue(PtWindow *w)
{
    pt_script(w,
        "const c=new MessageChannel();globalThis.got=[];onmessage=e=>got.push('w:'+e.data);"
        "c.port2.onmessage=e=>got.push('old:'+e.data);"
        "postMessage('first','*');c.port1.postMessage('for the port');"
        "globalThis.moved=structuredClone(c.port2,{transfer:[c.port2]});postMessage('second','*');",
        "mid queue: a window message, one for a started port, the port shipped, a second window message");
    pt_check(w, pt_drain(w) == 2, "mid queue: the two window messages run");
    pt_script(w,
        "assert(got.join()==='w:first,w:second',got.join());got.length=0;"
        "moved.onmessage=e=>got.push('new:'+e.data);",
        "mid queue: in order, the port's message gone with the port");
    pt_check(w, pt_drain(w) == 1, "mid queue: the port's message waited where it landed");
    pt_script(w, "assert(got.join()==='new:for the port',got.join());", "mid queue: and arrives there");
}

/* structuredClone of a port: the copy is a new port with the original's
 * partner and messages; and the refusals, each by its own text. */
static void pt_structured_clone(PtWindow *w)
{
    pt_script(w,
        "const c=new MessageChannel();globalThis.got=[];c.port2.onmessage=e=>got.push('old:'+e.data);"
        "c.port1.postMessage('q');"
        "const copy=structuredClone({p:c.port2,list:[c.port2]},{transfer:[c.port2]});"
        "assert(copy.p instanceof MessagePort&&copy.p!==c.port2&&copy.list[0]===copy.p,'one copy');"
        "copy.p.onmessage=e=>got.push('new:'+e.data);globalThis.copy=copy;"
        "function text(f,what,m){let e;try{f()}catch(x){e=x}"
        "assert(e&&e.name==='DataCloneError'&&e.message===m,what+': '+(e&&e.message));}"
        "text(()=>structuredClone(c.port2),'a port not in the list','A MessagePort is cloned only by transfer');"
        "text(()=>structuredClone(0,{transfer:[c.port2]}),'a shipped port',"
        "'A MessagePort that is closed or transferred cannot be transferred');"
        "const z=new MessageChannel();z.port1.close();text(()=>structuredClone(0,{transfer:[z.port1]}),'a closed port',"
        "'A MessagePort that is closed or transferred cannot be transferred');"
        "text(()=>structuredClone(0,{transfer:[copy.p,copy.p]}),'twice','An object is in the transfer list twice');"
        "text(()=>structuredClone(0,{transfer:[{}]}),'an object','Only an ArrayBuffer, an ImageBitmap or a MessagePort can be transferred');"
        "text(()=>copy.p.postMessage(0,[copy.p]),'itself','A port cannot transfer itself');"
        "const y=new MessageChannel();let caught=false;try{structuredClone([y.port1,()=>1],{transfer:[y.port1]})}catch(e){caught=true}"
        "assert(caught&&structuredClone(0,{transfer:[y.port1]})===0,'a refused clone ships nothing');"
        "const g=new MessageChannel();text(()=>structuredClone({get x(){g.port1.close();return 1}},{transfer:[g.port1]}),"
        "'closed by a getter','A MessagePort that is closed or transferred cannot be transferred');",
        "structuredClone: a port, and the refusals");
    pt_check(w, pt_drain(w) == 1, "structuredClone: the message waiting for the original");
    pt_script(w, "assert(got.join()==='new:q',got.join());", "structuredClone: reaches the copy");
    /* A getter that sends the port elsewhere refuses the outer clone, and
     * the outer record's refusal gives up nothing the inner one carries. */
    pt_script(w,
        "const s=new MessageChannel(),o=new MessageChannel();globalThis.s=s;got.length=0;"
        "o.port2.onmessage=e=>{globalThis.moved=e.ports[0];moved.onmessage=x=>got.push('moved:'+x.data)};"
        "let e;try{structuredClone({get x(){o.port1.postMessage(0,[s.port1]);return 1}},{transfer:[s.port1]})}catch(x){e=x}"
        "assert(e&&e.name==='DataCloneError','sent by a getter');",
        "structuredClone: a getter sends the port on");
    pt_check(w, pt_drain(w) == 1, "structuredClone: the getter's message runs");
    pt_script(w, "s.port2.postMessage('alive');", "structuredClone: the partner posts");
    pt_check(w, pt_drain(w) == 1, "structuredClone: to the port the getter sent");
    pt_script(w, "assert(got.join()==='moved:alive',got.join());", "structuredClone: which the refusal did not give up");
}

/* A message carrying a port and freed unread gives the port up: the
 * partner is disentangled and what waited for the port is dropped. A doomed
 * message is never made. Neither post after is a message of the binding's:
 * its bytes say so, since a partner left entangled with a port in flight,
 * or a doomed message delivered to the port it carries, would put a node
 * on that port's own list where no window sees it. */
static void pt_give_up(PtWindow *w)
{
    pt_script(w,
        "globalThis.g=new MessageChannel();globalThis.got=[];onmessage=()=>got.push('window');"
        "g.port1.onmessage=e=>got.push('g1:'+e.data);g.port2.postMessage('waiting');"
        "postMessage(0,{targetOrigin:'https://other.test',transfer:[g.port1]});"
        "globalThis.d=new MessageChannel();d.port2.onmessage=()=>got.push('doomed');d.port1.onmessage=()=>got.push('d1');",
        "give up: a message no window of that origin can hear");
    pt_check(w, !pt_fire(w), "give up: dropped unheard");
    size_t bytes = os64_dom_bytes(w->binding);
    pt_script(w, "g.port2.postMessage('after');assert(got.length===0);", "give up: the partner posts into nothing");
    pt_check(w, os64_dom_bytes(w->binding) == bytes, "give up: the partner was disentangled");
    pt_script(w, "d.port1.postMessage('x',[d.port2]);d.port1.postMessage('y');d.port2.postMessage('z');",
              "give up: a doomed message");
    pt_check(w, os64_dom_bytes(w->binding) == bytes, "give up: the doomed message was never made");
    pt_check(w, !pt_fire(w) && os64_dom_message_next(w->binding) == UINT64_MAX, "give up: nothing is queued");
    pt_script(w, "assert(got.length===0,got.join());", "give up: and nothing was heard");
    /* A getter that ships the port posted through drops its own post (a
     * departure from HTML, message.c § A PORT MOVES). */
    pt_script(w,
        "const s=new MessageChannel(),o=new MessageChannel();s.port2.onmessage=()=>got.push('s2');"
        "s.port1.postMessage({get x(){o.port1.postMessage(0,[s.port1]);return 1}});",
        "give up: a getter ships the port posted through");
    pt_check(w, !pt_fire(w), "give up: its own post is dropped");
    pt_script(w, "assert(got.length===0,got.join());", "give up: and not heard");
}

/* Pairs the engine's cycle collection frees, the ports held only by
 * messages waiting on other ports' lists: one shipped port held by a
 * message waiting on an unstarted port, and two each held by a message
 * waiting on the other. Each is built with the carried channel made before
 * the carrying one and after, so that the collection finalizes a port
 * before and after the one whose finalizer gives it up, and a give-up
 * meets a partner already finalized (port_disentangle). Nothing outlives
 * the collection, and the object count says so. And the other arrangement:
 * the given-up port kept by the page, its partner held by it alone, which
 * the give-up releases inside the collection and the next one frees. */
static void pt_collected(PtWindow *w)
{
    static const char *const kBuild[4] = {
        "const k=new MessageChannel(),a=new MessageChannel();a.port1.postMessage(0,[k.port1]);",
        "const a=new MessageChannel(),k=new MessageChannel();a.port1.postMessage(0,[k.port1]);",
        "const k=new MessageChannel(),a=new MessageChannel();a.port1.postMessage(0,[k.port1]);"
        "k.port2.postMessage(0,[a.port2]);",
        "const a=new MessageChannel(),k=new MessageChannel();a.port1.postMessage(0,[k.port1]);"
        "k.port2.postMessage(0,[a.port2]);",
    };
    char body[512];
    for (unsigned i = 0; i < 4; i++) {
        snprintf(body, sizeof(body), "globalThis.build=function(){%s};", kBuild[i]);
        pt_script(w, body, "collected: the builder");
        int64_t before = pt_objects(w->rt);
        pt_script(w, "build();", i < 2 ? "collected: a shipped port held by a waiting message"
                                       : "collected: two shipped ports held by each other's waiting messages");
        int64_t after = pt_objects(w->rt);
        pt_check(w, after == before, "collected: the collection frees every port");
        pt_check(w, os64_dom_message_next(w->binding) == UINT64_MAX, "collected: and nothing was queued");
    }
    pt_script(w,
        "globalThis.build=function(){const ch=new MessageChannel(),a=new MessageChannel();"
        "globalThis.kept=ch.port1;a.port1.postMessage(0,[kept]);};",
        "collected: the builder of a kept port");
    int64_t before = pt_objects(w->rt);
    pt_script(w, "build();", "collected: a kept port, shipped in a message waiting on an unstarted port");
    int64_t first = pt_objects(w->rt), second = pt_objects(w->rt);
    pt_script(w, "kept=undefined;", "collected: the kept port let go");
    int64_t last = pt_objects(w->rt);
    if (first != before + 2 || second != before + 1 || last != before)
        fprintf(stderr, "port transfer (%s) kept: objects %lld, then %lld, %lld, %lld\n", w->where,
                (long long)before, (long long)first, (long long)second, (long long)last);
    pt_check(w, first == before + 2, "collected: the partner the give-up released is left to the next collection");
    pt_check(w, second == before + 1, "collected: which frees it");
    pt_check(w, last == before, "collected: and the kept port goes with the page's hold");
}

/* A chain of ports, each shipped in a message waiting on the last, given up
 * in one close: freed at a constant depth (messages_free). A runtime of its
 * own, its engine allowed the chain's memory, made and run on a thread of
 * PT_NEST_STACK bytes. */
static void *pt_nest_thread(void *unused)
{
    (void)unused;
    os64_dom_options_t options = p2b_options(PT_URL);
    DomFixture f = fixture_new_capped(&options, (size_t)PT_NEST_DEPTH * 4096);
    if (!fixture_ready(&f)) return NULL;
    os64_js_outcome_t out;
    PtWindow w = {.where = "nest", .standalone = &f, .binding = f.binding,
                  .rt = JS_GetRuntime(os64_js_context(f.runtime, OS64_JS_ABI_ID, &out))};
    char body[768];
    snprintf(body, sizeof(body),
             "const h=new MessageChannel();let k=new MessageChannel();h.port1.postMessage(0,[k.port2]);"
             "for(let i=1;i<%d;i++){const next=new MessageChannel();k.port1.postMessage(0,[next.port2]);k=next;}"
             "globalThis.nest=h;",
             PT_NEST_DEPTH);
    /* What a first channel and a first transfer make once, made first. */
    pt_script(&w, "const a=new MessageChannel(),b=new MessageChannel();a.port1.postMessage(0,[b.port2]);a.port2.close();",
              "a channel warmed");
    int64_t before = pt_objects(w.rt);
    pt_script(&w, body, "a chain of ports in waiting messages");
    pt_script(&w, "nest.port2.close();nest=undefined;", "given up in one close");
    int64_t after = pt_objects(w.rt);
    if (after != before) fprintf(stderr, "port transfer nest: objects %lld before, %lld after\n",
                                 (long long)before, (long long)after);
    pt_check(&w, after == before, "every port of the chain is freed");
    fixture_free(&f);
    return NULL;
}

static void pt_nest(void)
{
    pthread_attr_t attr;
    pthread_t thread;
    bool made = pthread_attr_init(&attr) == 0 && pthread_attr_setstacksize(&attr, PT_NEST_STACK) == 0 &&
                pthread_create(&thread, &attr, pt_nest_thread, NULL) == 0;
    check(made, "port transfer (nest): its thread");
    if (made) pthread_join(thread, NULL);
    pthread_attr_destroy(&attr);
}

static void pt_window_cases(PtWindow *w)
{
    pt_self_post(w);
    pt_port_carries_port(w);
    pt_ship_mid_queue(w);
    pt_structured_clone(w);
    pt_give_up(w);
    pt_collected(w);
}

/* ── Between windows ─────────────────────────────────────────────────── */

static bool pt_fm(os64_js_realm_t *realm, const char *body, const char *name)
{
    static char source[16384];
    int n = snprintf(source, sizeof(source), "%s{%s}", STORAGE_ASSERT, body);
    check(n > 0 && (size_t)n < sizeof(source), "port transfer: script fits");
    return realm_script(realm, source, name);
}

/* What started this slice first: a cross-origin frame hands its parent a
 * port through window.postMessage, the two talk over it both ways, and a
 * message over it carries a further port that works. */
static void pt_frame_hands_parent_a_port(CeFixture *f)
{
    os64_dom_t **b = f->bindings;
    pt_fm(ce_realms[0], "onmessage=e=>{globalThis.pe=e};globalThis.agot=[];", "frame port: the parent listens");
    pt_fm(ce_realms[1],
        "globalThis.ch=new MessageChannel();globalThis.got=[];"
        "ch.port1.onmessage=e=>got.push(e.data);"
        "PA.postMessage('handshake','*',[ch.port2]);",
        "frame port: the cross-origin child posts its parent a port");
    check(b[1]->messages == NULL && fm_fire(b[0]) && !fm_fire(b[0]), "frame port: the parent's task runs");
    pt_fm(ce_realms[0],
        "assert(pe.data==='handshake'&&pe.origin==='https://authority-b.test'&&pe.source===PB,'from the child');"
        "assert(pe.ports.length===1&&pe.ports[0] instanceof MessagePort,'carrying a port of this realm');"
        "globalThis.port=pe.ports[0];"
        "port.onmessage=e=>{agot.push(e.data);if(e.ports.length){globalThis.extra=e.ports[0];"
        "extra.onmessage=x=>agot.push('extra:'+x.data)}};"
        "port.postMessage('hello child');",
        "frame port: the parent answers over it");
    check(b[0]->messages == NULL && fm_fire(b[1]) && !fm_fire(b[1]), "frame port: the answer is the child's task");
    pt_fm(ce_realms[1],
        "assert(got.join()==='hello child',got.join());"
        "const k=new MessageChannel();k.port1.onmessage=e=>got.push('k:'+e.data);"
        "ch.port1.postMessage('with a port',[k.port2]);",
        "frame port: the child sends a further port over the channel");
    check(fm_fire(b[0]) && !fm_fire(b[0]), "frame port: the parent hears it");
    pt_fm(ce_realms[0], "assert(agot.join()==='with a port'&&extra instanceof MessagePort);extra.postMessage('via extra');",
          "frame port: the parent uses the further port");
    check(fm_fire(b[1]) && !fm_fire(b[1]), "frame port: the child hears it");
    pt_fm(ce_realms[1], "assert(got.join()==='hello child,k:via extra',got.join());", "frame port: it works");
    for (unsigned i = 0; i < 5; i++) check(fm_empty(b[i]), "frame port: every queue is empty");
}

/* Messages follow a port between windows: queued before it moved, posted
 * while it was in flight, and posted by a getter that sends the partner on
 * during the post; the original is inert in its own window. */
static void pt_follow(CeFixture *f)
{
    os64_dom_t **b = f->bindings;
    pt_fm(ce_realms[1], "globalThis.bgot=[];onmessage=e=>{const p=e.ports[0];globalThis.bp=p;p.onmessage=x=>bgot.push(x.data)};",
          "port follows: the child starts what arrives");
    pt_fm(ce_realms[0],
        "const c=new MessageChannel();globalThis.c=c;c.port2.onmessage=()=>{throw Error('the original heard')};"
        "c.port1.postMessage(1);c.port1.postMessage(2);PB.postMessage(0,'*',[c.port2]);c.port1.postMessage(3);"
        "c.port2.postMessage('x');c.port2.start();c.port2.close();",
        "port follows: two queued, the port sent, one more posted");
    check(b[0]->messages == NULL, "port follows: nothing stays on the sender's queue");
    check(fm_fire(b[1]) && fm_drain(b[1]) == 3, "port follows: the three run where it landed");
    pt_fm(ce_realms[1], "assert(bgot.join()==='1,2,3',bgot.join());bgot.length=0;", "port follows: in order");
    pt_fm(ce_realms[0],
        "const d=new MessageChannel();d.port2.onmessage=()=>{throw Error('the original heard')};"
        "d.port1.postMessage({get v(){PB.postMessage(0,'*',[d.port2]);return 'got there'}});",
        "port follows: a getter sends the partner on during the post");
    check(fm_fire(b[1]) && fm_drain(b[1]) == 1 && fm_empty(b[0]), "port follows: the message went with it");
    pt_fm(ce_realms[1], "assert(bgot.length===1&&bgot[0].v==='got there',JSON.stringify(bgot));", "port follows: followed");
}

/* A port's message is the poster's binding's memory wherever it lands
 * (message.c § A PORT MOVES): its window departs with its nodes on another
 * window's queue, or on the list of a port in flight to a third, and the
 * cluster is freed in that state, each binding's books balanced
 * (ce_close's memory_balanced, then every allocation released). The
 * cluster drains its members in order, so B (1) posting to A (0) has the
 * holder drained first, and B to C (2) the owner first. */
static void pt_departure_cases(int policy)
{
    os64_js_outcome_t out;
    for (unsigned scene = 0; scene < 4; scene++) {
        CeFixture f;
        DBrowsingContext *c[5];
        if (!fm_open(&f, policy, 0, c)) { check(false, "port departure: fixture"); ce_close(&f); continue; }
        os64_dom_t **b = f.bindings;
        unsigned holder = scene == 1 ? 2 : 0;
        const char *proxy = holder == 2 ? "PC" : "PA";
        char body[512];
        snprintf(body, sizeof(body), "globalThis.ch=new MessageChannel();%s.postMessage(0,'*',[ch.port2]);", proxy);
        pt_fm(ce_realms[1], body, "port departure: the child sends a port");
        pt_fm(ce_realms[holder], "onmessage=e=>{globalThis.q=e.ports[0];q.onmessage=()=>{}};",
              "port departure: the holder starts it");
        check(fm_fire(b[holder]), "port departure: it lands");
        if (scene == 3)
            pt_fm(ce_realms[0], "PC.postMessage(0,'*',[q]);", "port departure: the holder sends it on to C");
        pt_fm(ce_realms[1], "ch.port1.postMessage('from b');ch.port1.postMessage('again');",
              "port departure: the child posts to it");
        check(d_browsing_context_discard(c[1], d_browsing_context_generation(c[1]), &out) == OS64_JS_OK &&
              os64_dom_depart_finish(b[1], &out) == OS64_JS_OK, "port departure: the child departs");
        check(fm_empty(b[1]), "port departure: the child's own queue is empty");
        if (scene == 2) {
            pt_fm(ce_realms[0], "globalThis.heardFrom=[];q.onmessage=e=>heardFrom.push(e.data);",
                  "port departure: the holder listens");
            check(fm_drain(b[0]) == 2, "port departure: what the departed child posted runs");
            pt_fm(ce_realms[0], "assert(heardFrom.join()==='from b,again',heardFrom.join());",
                  "port departure: in order");
        }
        ce_close(&f);
    }
}

/* A port's message is stamped at its post (CLOCKS.md § 4): its task runs
 * 5 ms later on the standalone window's clock (p2b's, which a case moves)
 * and its timeStamp is the post. The clock is moved off 0 first, which is
 * the host's "no instant". */
static void pt_post_clock(PtWindow *w)
{
    p2b_advance(1000);
    pt_script(w,
        "const k=new MessageChannel();globalThis.k=k;k.port2.onmessage=e=>{globalThis.stamp=e.timeStamp};"
        "globalThis.posted=performance.now();k.port1.postMessage('m');",
        "a post's clock: posted");
    p2b_advance(5);
    pt_check(w, pt_drain(w) == 1, "a post's clock: delivered");
    pt_script(w, "assert(stamp===posted&&performance.now()>stamp,'stamped at its post: '+stamp+' '+posted);",
              "a post's clock: stamped at its post");
}

static void dom_port_transfer_cases(void)
{
    os64_dom_options_t options = p2b_options(PT_URL);
    DomFixture standalone = fixture_new(&options);
    if (fixture_ready(&standalone)) {
        os64_js_outcome_t out;
        PtWindow w = {.where = "standalone", .standalone = &standalone, .binding = standalone.binding,
                      .rt = JS_GetRuntime(os64_js_context(standalone.runtime, OS64_JS_ABI_ID, &out))};
        pt_window_cases(&w);
        pt_post_clock(&w);
        fixture_free(&standalone);
    }
    pt_nest();
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        CeFixture f;
        DBrowsingContext *c[5];
        if (!fm_open(&f, policy, 0, c)) { check(false, "port transfer: fixture"); ce_close(&f); continue; }
        if (policy == OS64_JS_TEARDOWN_FATAL) {
            PtWindow w = {.where = "member", .realm = ce_realms[0], .binding = f.bindings[0],
                          .rt = JS_GetRuntime(ce_contexts[0])};
            pt_window_cases(&w);
        }
        pt_frame_hands_parent_a_port(&f);
        pt_follow(&f);
        ce_close(&f);
        pt_departure_cases(policy);
    }
}
