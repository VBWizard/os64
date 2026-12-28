/* A DOCUMENT BEING LEFT (dom.h, os64_dom_leaving): the three events a host
 * dispatches as Chrome 159 makes them, the interface of two of them, what
 * no longer opens from inside a handler, the requests that outlive the
 * page, and the word a page is given for a listener it may not have. The
 * order the events come in is the host's (yonder.c § Leaving a page). */

#define LEAVING_URL "https://example.test/doc/page"

typedef struct { unsigned alerts, refused, updates; } LeavingHost;
static void leaving_alert(void *opaque, const char *text, size_t length)
{
    (void)text; (void)length;
    ((LeavingHost *)opaque)->alerts++;
}
static void leaving_unload_refused(void *opaque) { ((LeavingHost *)opaque)->refused++; }
static bool leaving_update(void *opaque, const char *url, const char *state, size_t length, bool push)
{
    (void)url; (void)state; (void)length; (void)push;
    ((LeavingHost *)opaque)->updates++;
    return true;
}
static bool leaving_fragment(void *opaque, const char *url, bool replace)
{
    (void)url; (void)replace;
    ((LeavingHost *)opaque)->updates++;
    return true;
}
static uint32_t leaving_length(void *opaque) { (void)opaque; return 1; }

static DomFixture leaving_fixture(LeavingHost *host, FakeNet *net, bool unload_allowed)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = LEAVING_URL;
    options.shadow_trees = true; /* Event's `composed` */
    options.alert = leaving_alert;
    options.alert_opaque = host;
    options.host_opaque = host;
    options.unload_refused = unload_allowed ? NULL : leaving_unload_refused;
    DomFixture f = fixture_new(&options);
    if (f.binding == NULL) return f;
    const os64_dom_network_t network = {net_start, net_cancel, net_run, net_release, net, net_more, net_leave};
    os64_dom_set_network(f.binding, &network);
    const os64_dom_history_t history = {leaving_update, leaving_fragment, leaving_length, host};
    os64_dom_set_history(f.binding, &history);
    return f;
}

static void leaving_event(DomFixture *f, const char *type, const char *what)
{
    bool page = strcmp(type, "pagehide") == 0 || strcmp(type, "pageshow") == 0;
    bool visibility = strcmp(type, "visibilitychange") == 0;
    os64_dom_event_t ev = {.type = type, .kind = page ? OS64_DOM_EVENT_PAGE : OS64_DOM_EVENT_PLAIN,
                           .bubbles = page || visibility, .cancelable = page};
    os64_js_outcome_t outcome;
    os64_js_status_t status = os64_dom_dispatch(f->binding, visibility ? f->document->document : NULL, &ev, NULL, &outcome);
    if (status != OS64_JS_OK) fprintf(stderr, "%s: %d %s\n", type, status, outcome.message);
    check(status == OS64_JS_OK, what);
}

/* The events' shapes, from every place that hears them. */
static void leaving_shape_cases(void)
{
    LeavingHost host = {0};
    FakeNet net = {0};
    DomFixture f = leaving_fixture(&host, &net, true);
    if (!fixture_ready(&f)) return;
    check(!os64_dom_listens(f.binding, "pagehide") && !os64_dom_listens(f.binding, "pageshow") &&
          !os64_dom_listens(f.binding, "unload") && !os64_dom_listens(f.binding, "visibilitychange"),
          "leaving: a page that listens for none is asked nothing");
    dom_script(&f, STORAGE_ASSERT
        "globalThis.log=[];const h=e=>log.push([e.type,e.constructor.name,e.bubbles,e.cancelable,e.eventPhase,"
        "e.target===document,e.currentTarget===window?'window':e.currentTarget===document?'document':'?',e.isTrusted,"
        "e.composed,'persisted' in e?e.persisted:'none',document.visibilityState,document.hidden].join());"
        "for(const t of ['pageshow','pagehide','visibilitychange','unload']){window.addEventListener(t,h);document.addEventListener(t,h)}",
        "leaving: the listeners");
    check(os64_dom_listens(f.binding, "pagehide") && os64_dom_listens(f.binding, "unload"),
          "leaving: a page that listens is asked");
    leaving_event(&f, "pageshow", "leaving: pageshow");
    os64_dom_leaving(f.binding);
    leaving_event(&f, "pagehide", "leaving: pagehide");
    os64_dom_set_hidden(f.binding, true);
    leaving_event(&f, "visibilitychange", "leaving: visibilitychange");
    leaving_event(&f, "unload", "leaving: unload");
    dom_script(&f, STORAGE_ASSERT
        "const want=['pageshow,PageTransitionEvent,true,true,2,true,window,true,false,false,visible,false',"
        "'pagehide,PageTransitionEvent,true,true,2,true,window,true,false,false,visible,false',"
        "'visibilitychange,Event,true,false,2,true,document,true,false,none,hidden,true',"
        "'visibilitychange,Event,true,false,3,true,window,true,false,none,hidden,true',"
        "'unload,Event,false,false,2,true,window,true,false,none,hidden,true'];"
        "assert(log.length===want.length,log.join(' | '));want.forEach((w,i)=>assert(log[i]===w,log[i]+' for '+w));",
        "leaving: each event as Chrome 159 makes it");
    os64_dom_set_hidden(f.binding, false);
    dom_script(&f, STORAGE_ASSERT "assert(document.visibilityState==='visible'&&document.hidden===false);"
        "const d=document.implementation.createHTMLDocument('');assert(d.visibilityState==='hidden'&&d.hidden);",
        "leaving: shown again; a document no window shows is hidden either way");
    fixture_free(&f);

    /* Handlers: window's properties, a body's, and a body's attributes. */
    f = leaving_fixture(&host, &net, true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "globalThis.log=[];const b=document.body;"
        "b.setAttribute('onpagehide','log.push(\"attr \"+event.type+(this===window))');"
        "b.setAttribute('onunload','log.push(\"unload\")');assert(typeof window.onunload==='function','the attribute is a handler');"
        "b.onpageshow=()=>log.push('show');"
        "assert(window.onpageshow===b.onpageshow&&typeof window.onpagehide==='function');",
        "leaving: handlers");
    check((os64_dom_handler_attributes(f.document) & os64_dom_handler_bit("pagehide")) != 0,
          "leaving: a page with only the attribute is known to listen");
    leaving_event(&f, "pageshow", "leaving: onpageshow");
    leaving_event(&f, "pagehide", "leaving: onpagehide");
    leaving_event(&f, "unload", "leaving: onunload");
    dom_script(&f, STORAGE_ASSERT "assert(log.join()==='show,attr pagehidetrue,unload',log.join());",
               "leaving: each handler ran at window");
    fixture_free(&f);
}

/* new PageTransitionEvent. */
static void leaving_interface_cases(void)
{
    LeavingHost host = {0};
    FakeNet net = {0};
    DomFixture f = leaving_fixture(&host, &net, true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "const P=PageTransitionEvent;assert(P.length===1&&P.name==='PageTransitionEvent'&&Object.getPrototypeOf(P)===Event);"
        "const d=Object.getOwnPropertyDescriptor(P.prototype,'persisted');"
        "assert(d.get&&!d.set&&d.enumerable&&d.configurable,'an accessor of the prototype');"
        "let e=new P('x');assert(e instanceof P&&e instanceof Event&&e.persisted===false&&!e.bubbles&&!e.cancelable&&!e.isTrusted);"
        "e=new P('pagehide',{persisted:1,bubbles:true,cancelable:true});assert(e.persisted===true&&e.bubbles&&e.cancelable);"
        "assert(!Object.hasOwn(e,'persisted'));"
        "const order=[];new P('x',{get persisted(){order.push('p')},get bubbles(){order.push('b')},get cancelable(){order.push('c')}});"
        "assert(order.join()==='b,c,p',order.join());"
        "throws('TypeError',()=>new P());throws('TypeError',()=>new P('x',1));throws('TypeError',()=>P('x'));"
        "throws('RangeError',()=>new P('x',{get persisted(){throw RangeError('r')}}));"
        "throws('TypeError',()=>d.get.call(new Event('x')));throws('TypeError',()=>d.get.call({}));"
        "class Q extends P{};assert(new Q('x',{persisted:true}).persisted===true&&new Q('x') instanceof Q);"
        "throws('NotSupportedError',()=>document.createEvent('PageTransitionEvent'));",
        "PageTransitionEvent: the interface");
    fixture_free(&f);
}

/* What a handler finds closed, asked before and after. */
static void leaving_door_cases(void)
{
    LeavingHost host = {0};
    FakeNet net = {.run_ok = true, .run_answer = net_answer_of(200, "https://example.test/sync", "", "s")};
    DomFixture f = leaving_fixture(&host, &net, true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "globalThis.sync=()=>{const x=new XMLHttpRequest();x.open('GET','/sync',false);x.send();return x.responseText};"
        "alert('a');assert(sync()==='s');history.pushState(1,'','/a');",
        "leaving: the doors before");
    check(host.alerts == 1 && net.runs == 1 && host.updates == 1, "leaving: each reached the host");
    os64_dom_leaving(f.binding);
    dom_script(&f, STORAGE_ASSERT
        "assert(alert('a')===undefined&&confirm('c')===false&&prompt('p')===null,'dialogs');"
        "assert(window.open('/w')===null&&window.open('/w','_self')===null&&document.open('/w','_blank','')===null,'open');"
        "throws('NetworkError',sync);"
        "const before=document.documentElement.outerHTML;"
        "document.write('<p>w');document.writeln('w');assert(document.open()===document);document.close();"
        "assert(document.documentElement.outerHTML===before,'the document stays');"
        "location='/n';location.href='/n';location.assign('/n');location.replace('/n');location.reload();location.hash='#h';"
        "history.back();history.go(0);history.go(-2);"
        "const a=document.body.appendChild(document.createElement('a'));a.href='/followed';a.click();"
        "const m=document.body.appendChild(document.createElement('form'));m.action='/sent';m.submit();m.requestSubmit();"
        "assert(location.pathname==='/a'&&location.hash==='','the address stays');"
        "throws('SyntaxError',()=>{location.href='http://a b/'});"
        "history.pushState({k:1},'','/pushed');assert(location.pathname==='/pushed'&&history.state.k===1,'its own address moves');",
        "leaving: the doors in a handler");
    check(host.alerts == 1 && net.runs == 1, "leaving: no dialog, and nothing sent to wait for");
    check(host.updates == 1, "leaving: the session hears of no entry");
    os64_dom_navigation_t ask;
    check(!os64_dom_take_navigation(f.binding, &ask), "leaving: no navigation is owed");
    fixture_free(&f);

    /* An ask made before stands: the host's own to void. */
    f = leaving_fixture(&host, &net, true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "location='/first';", "leaving: an ask before");
    os64_dom_leaving(f.binding);
    dom_script(&f, "location='/second';", "leaving: an ask after");
    check(os64_dom_take_navigation(f.binding, &ask) && strcmp(ask.url, "https://example.test/first") == 0,
          "leaving: what was asked before is what is owed");
    os64_dom_blob_release(ask.blob);
    fixture_free(&f);
}

/* A request made while leaving outlives the page, whatever its kind; one
 * made before goes as it was asked. */
static void leaving_request_cases(void)
{
    LeavingHost host = {0};
    FakeNet net = {0};
    DomFixture f = leaving_fixture(&host, &net, true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "globalThis.q=e=>{};fetch('/before').catch(q);", "leaving: a request before");
    os64_dom_leaving(f.binding);
    dom_script(&f,
        "fetch('/plain',{method:'POST',body:'p'}).catch(q);fetch('/keep',{keepalive:true}).catch(q);"
        "const x=new XMLHttpRequest();x.open('POST','/xhr');x.send('x');navigator.sendBeacon('/beacon','b');",
        "leaving: requests in a handler");
    check(net.count == 5 && !net.seen[0].outlives && net.seen[1].outlives && net.seen[2].outlives &&
          net.seen[3].outlives && net.seen[4].outlives, "leaving: each of the handler's outlives its page");
    check(net.seen[1].body_length == 1 && net.seen[1].body[0] == 'p' && strcmp(net.seen[3].url, "https://example.test/xhr") == 0,
          "leaving: as it was asked");
    fixture_free(&f);
    check(net.cancels == 1 && net.seen[0].cancelled, "leaving: the page's end cancels what it asked for before");
    check(net.leaves == 3 && net.seen[1].left && net.seen[2].left && net.seen[3].left,
          "leaving: and leaves the handler's with the host");
}

/* The word for a page that may not hear unload: once a listener or handler
 * of window's, and for no other type or target. */
static void leaving_refused_cases(void)
{
    LeavingHost host = {0};
    FakeNet net = {0};
    DomFixture f = leaving_fixture(&host, &net, false);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "globalThis.ran=0;globalThis.u=()=>ran++;window.addEventListener('unload',u);window.addEventListener('unload',u);",
               "unload refused: a listener, and the same again");
    check(host.refused == 1, "unload refused: said once for one listener");
    dom_script(&f, "window.onunload=u;window.onunload=()=>ran++;", "unload refused: a handler, and another in its place");
    check(host.refused == 2, "unload refused: said once for the handler");
    dom_script(&f, "window.addEventListener('pagehide',u);document.body.addEventListener('unload',u);"
               "window.removeEventListener('unload',u);window.onunload=null;",
               "unload refused: another type, another target, a removal");
    check(host.refused == 2, "unload refused: nothing more is said");
    dom_script(&f, STORAGE_ASSERT "window.addEventListener('unload',u);window.dispatchEvent(new Event('unload'));assert(ran===1);",
               "unload refused: a script's own event is still heard");
    check(host.refused == 3, "unload refused: a listener added again is said again");
    /* Chrome 159 makes no handler of the attribute then (the kit's
     * workerscope/leave/p3.txt), and makes one where the event is allowed. */
    dom_script(&f, STORAGE_ASSERT "ran=0;document.body.setAttribute('onunload','ran++');"
               "assert(window.onunload===null,'no handler of the attribute');window.dispatchEvent(new Event('unload'));assert(ran===1,ran);",
               "unload refused: a body's attribute is no handler");
    fixture_free(&f);
}

static void dom_leaving_cases(void)
{
    leaving_shape_cases();
    leaving_interface_cases();
    leaving_door_cases();
    leaving_request_cases();
    leaving_refused_cases();
}
