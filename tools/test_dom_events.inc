/* D7a: events, handler attributes, timers, the asks a script makes, and the
 * script-element flags (DOM_D7.md § The cut). Each rule has its own case. */
#define DOM_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}" \
    "function throws(n,f){let caught=false;try{f()}catch(e){caught=true;assert(e.name===n,'wanted '+n+' got '+e.name)}assert(caught,'no '+n);}"
static uint64_t event_clock;
static uint64_t event_now(void *opaque) { (void)opaque; return event_clock; }
static const os64_html_node_t *connected_scripts[16];
static size_t connected_count;
static const os64_html_node_t *activated_node;
static os64_dom_activation_t activated_what;
static size_t activations;
static os64_dom_script_answer_t event_connected(void *opaque, const os64_html_node_t *script)
{
    check(opaque == &event_clock, "script notice receives the host's context");
    if (connected_count < 16) connected_scripts[connected_count] = script;
    connected_count++;
    return OS64_DOM_SCRIPT_TAKEN;
}
static void event_activate(void *opaque, const os64_html_node_t *node, os64_dom_activation_t what)
{
    check(opaque == &event_clock, "activation receives the host's context");
    activated_node = node;
    activated_what = what;
    activations++;
}
/* document.write's host end: what each call handed over, and what the
 * host answers (BAD_ARGUMENT: no insertion point, as a finished page has). */
static char written[256];
static size_t writes, last_write_length;
static int64_t write_answer = OS64_HTML_BAD_ARGUMENT;
static int64_t event_write(void *opaque, const char *utf8, size_t length)
{
    check(opaque == &event_clock, "write receives the host's context");
    writes++;
    last_write_length = length;
    if (write_answer != OS64_HTML_BAD_ARGUMENT && strlen(written) + length < sizeof(written))
        strncat(written, utf8, length);
    return write_answer;
}
static const char event_html[] =
    "<!doctype html><html><head><title>events</title></head>"
    "<body onload=\"log.push('body onload '+(event.target===document)+' '+(this===window))\">"
    "<div id=outer><p id=inner><a id=link href=\"next.html\">link</a></p></div>"
    "<div id=scoped onclick=\"log.push(id+' '+(typeof getElementById)+' '+(this===event.currentTarget))\"></div>"
    "<form id=form action=/send><input id=field onclick=\"log.push(typeof requestSubmit)\">"
    "<input id=tick type=checkbox><button id=go>go</button><button id=undo type=reset>undo</button></form>"
    "<div id=broken onclick=\"log.push('broken'\"></div>"
    "<div id=escape onclick=\"}),(function(){log.push('escaped')\"></div>"
    "<div id=falsy onclick=\"return false\"></div>"
    "<div id=first onclick=\"log.push('attribute first')\"></div>"
    "<span id=wrapless onmousedown=\"log.push('ancestor attribute')\"><b id=deep>deep</b></span>"
    "</body></html>";
static DomFixture event_fixture_with(const char *html, const char *url, bool modern, bool shadow_trees);
static DomFixture event_fixture(const char *html, const char *url)
{
    return event_fixture_with(html, url, true, false);
}
static DomFixture event_fixture_switched(const char *html, const char *url, bool modern)
{
    return event_fixture_with(html, url, modern, false);
}
/* shadow_trees: an event's composed is a member only with shadow trees
 * (shadow.c), so a case reading it asks for them. */
static DomFixture event_fixture_with(const char *html, const char *url, bool modern, bool shadow_trees)
{
    DomFixture fixture = {0};
    os64_html_options_t html_options = os64_html_options_default();
    html_options.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&html_options);
    if (!parser) return fixture;
    os64_html_parser_feed(parser, html, strlen(html));
    fixture.document = os64_html_parser_finish(parser);
    fixture.state = os64_page_state_create(fixture.document, 0);
    os64_js_config_t config = fixture_config();
    config.limits.jobs_per_turn = 100000;
    fixture.runtime = create_fixture(&config);
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = modern;
    options.shadow_trees = shadow_trees;
    options.url = url;
    options.now_ms = event_now;
    options.script_connected = event_connected;
    options.activate = event_activate;
    options.write = event_write;
    options.host_opaque = &event_clock;
    os64_js_outcome_t outcome;
    if (fixture.runtime && fixture.state)
        fixture.binding = os64_dom_create(fixture.runtime, fixture.document, fixture.state, &options, &outcome);
    connected_count = activations = 0;
    activated_node = NULL;
    event_clock = 1000;
    written[0] = '\0';
    writes = last_write_length = 0;
    write_answer = OS64_HTML_BAD_ARGUMENT;
    return fixture;
}
static os64_dom_event_t plain_event(const char *type, bool bubbles, bool cancelable)
{
    os64_dom_event_t event = {0};
    event.type = type;
    event.bubbles = bubbles;
    event.cancelable = cancelable;
    return event;
}
static os64_js_status_t host_dispatch(DomFixture *f, const char *id, const char *type, bool *prevented)
{
    os64_dom_event_t event = plain_event(type, true, true);
    os64_js_outcome_t outcome;
    os64_html_node_t *node = id ? native_id(f->document->document, id) : NULL;
    return os64_dom_dispatch(f->binding, node, &event, prevented, &outcome);
}
#define LOG_IS(expected) "if(log.join('|')!==" expected ")throw Error('log: '+log.join('|'));log.length=0;"

static void dom_event_dispatch_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://example.test/dir/page.html?q=1#top");
    if (!fixture_ready(&f)) return;
    dom_script(&f, DOM_ASSERT "globalThis.log=[];"
        "const outer=document.getElementById('outer'),inner=document.getElementById('inner'),link=document.getElementById('link');"
        "function mark(n){return e=>log.push(n+':'+e.eventPhase+':'+(e.currentTarget===window?'window':e.currentTarget.id||e.currentTarget.nodeName))}"
        "window.addEventListener('click',mark('wc'),true);document.addEventListener('click',mark('dc'),{capture:true});"
        "outer.addEventListener('click',mark('oc'),true);link.addEventListener('click',mark('tb'));"
        "link.addEventListener('click',mark('tc'),true);outer.addEventListener('click',mark('ob'));"
        "document.addEventListener('click',mark('db'));window.addEventListener('click',mark('wb'));"
        "const dup=mark('dup');link.addEventListener('click',dup);link.addEventListener('click',dup);"
        "link.addEventListener('click',{handleEvent(e){log.push('object '+(this!==e.currentTarget))}});",
        "event-order-setup.js");
    bool prevented = true;
    os64_js_outcome_t outcome;
    check(host_dispatch(&f, "link", "click", &prevented) == OS64_JS_OK && !prevented,
          "a host click runs as one task");
    dom_script(&f, LOG_IS("'wc:1:window|dc:1:#document|oc:1:outer|tc:2:link|tb:2:link|dup:2:link|object true|"
        "ob:3:outer|db:3:#document|wb:3:window'"), "event-order.js");
    dom_script(&f, DOM_ASSERT
        "const p=document.getElementById('inner');let n=0;"
        "const once=()=>{n++};p.addEventListener('ping',once,{once:true});"
        "p.dispatchEvent(new Event('ping'));p.dispatchEvent(new Event('ping'));assert(n===1,'once ran '+n);"
        "const late=()=>log.push('late');const gone=()=>log.push('gone');"
        "p.addEventListener('pong',()=>{log.push('first');p.addEventListener('pong',late);p.removeEventListener('pong',gone)});"
        "p.addEventListener('pong',gone);p.dispatchEvent(new Event('pong'));"
        LOG_IS("'first'")
        "p.dispatchEvent(new Event('pong'));" LOG_IS("'first|late'")
        "p.addEventListener('stop',e=>{log.push('a');e.stopImmediatePropagation()});p.addEventListener('stop',()=>log.push('b'));"
        "document.addEventListener('stop',()=>log.push('doc'));p.dispatchEvent(new Event('stop',{bubbles:true}));"
        LOG_IS("'a'")
        "document.addEventListener('still',()=>log.push('doc capture'),true);document.addEventListener('still',()=>log.push('doc bubble'));"
        "p.addEventListener('still',()=>log.push('target'));p.dispatchEvent(new Event('still'));"
        LOG_IS("'doc capture|target'")
        "p.addEventListener('half',e=>{e.cancelBubble=true;log.push('p')});document.body.addEventListener('half',()=>log.push('body'));"
        "p.dispatchEvent(new Event('half',{bubbles:true}));" LOG_IS("'p'")
        "const plain=new Event('quiet',{cancelable:false});p.addEventListener('quiet',e=>{e.preventDefault();e.returnValue=false});"
        "assert(p.dispatchEvent(plain)===true&&!plain.defaultPrevented,'uncancelable ignores preventDefault');"
        "const loud=new Event('loud',{cancelable:true});p.addEventListener('loud',e=>{e.returnValue=false});"
        "assert(p.dispatchEvent(loud)===false&&loud.defaultPrevented&&loud.returnValue===false,'returnValue=false cancels');"
        "assert(loud.target===p&&loud.srcElement===p&&loud.currentTarget===null&&loud.eventPhase===0,'event after dispatch');"
        "assert(Event.AT_TARGET===2&&loud.BUBBLING_PHASE===3&&loud instanceof Event,'event constants');"
        "const old=document.createEvent('HTMLEvents');throws('InvalidStateError',()=>p.dispatchEvent(old));"
        "old.initEvent('legacy',true,true);p.addEventListener('legacy',e=>log.push('legacy '+e.bubbles+' '+e.cancelable));"
        "p.dispatchEvent(old);" LOG_IS("'legacy true true'")
        "p.addEventListener('nest',e=>{log.push('outer');Promise.resolve().then(()=>log.push('outer job'));"
        "p.dispatchEvent(new Event('inner'));log.push('outer done')});"
        "p.addEventListener('inner',()=>{log.push('inner');Promise.resolve().then(()=>log.push('inner job'))});",
        "event-rules.js");
    check(host_dispatch(&f, "inner", "nest", &prevented) == OS64_JS_OK, "a nested dispatchEvent is part of one task");
    dom_script(&f, LOG_IS("'outer|inner|outer done|outer job|inner job'"), "event-nested.js");
    dom_script(&f, "const t=document.getElementById('inner');"
        "t.addEventListener('two',()=>{log.push('l1');Promise.resolve().then(()=>log.push('l1 job'))});"
        "t.addEventListener('two',()=>log.push('l2'));"
        "t.addEventListener('throws',()=>{throw Error('listener threw')});t.addEventListener('throws',()=>log.push('next ran'));",
        "event-checkpoint-setup.js");
    check(host_dispatch(&f, "inner", "two", &prevented) == OS64_JS_OK, "two host listeners");
    dom_script(&f, LOG_IS("'l1|l1 job|l2'"), "event-checkpoint.js");
    os64_dom_event_t throwing = plain_event("throws", true, true);
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "inner"), &throwing, &prevented, &outcome) ==
          OS64_JS_EXCEPTION && strstr(outcome.message, "listener threw"),
          "a throwing listener is the dispatch's reported exception");
    dom_script(&f, LOG_IS("'next ran'"), "event-throw-next.js");
    dom_script(&f, "document.getElementById('outer').addEventListener('deep',()=>{throw Error('deep listener')});"
        "document.getElementById('inner').addEventListener('nested-throw',()=>{"
        "document.getElementById('outer').dispatchEvent(new Event('deep'));log.push('still running')})", "event-report-setup.js");
    os64_dom_event_t nested = plain_event("nested-throw", true, true);
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "inner"), &nested, &prevented, &outcome) ==
          OS64_JS_EXCEPTION && strstr(outcome.message, "deep listener"),
          "a nested listener's error is folded into the host dispatch");
    dom_script(&f, LOG_IS("'still running'"), "event-report.js");
    dom_script(&f, "document.getElementById('outer').dispatchEvent(new Event('deep'))", "event-report-script.js");
    check(os64_dom_take_report(f.binding, &outcome) && strstr(outcome.message, "deep listener") &&
          !os64_dom_take_report(f.binding, &outcome), "a script task's nested error is taken once");
    fixture_free(&f);
}

static void dom_event_handler_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://example.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    bool prevented;
    os64_js_outcome_t outcome;
    dom_script(&f, "globalThis.log=[];", "handler-setup.js");
    check(host_dispatch(&f, "deep", "mousedown", &prevented) == OS64_JS_OK,
          "a handler attribute on an unwrapped ancestor");
    dom_script(&f, LOG_IS("'ancestor attribute'")
        "document.getElementById('first').addEventListener('click',()=>log.push('listener'))", "handler-ancestor.js");
    check(host_dispatch(&f, "first", "click", &prevented) == OS64_JS_OK, "parser attribute and a later listener");
    dom_script(&f, LOG_IS("'attribute first|listener'"), "handler-parser-first.js");
    check(host_dispatch(&f, "scoped", "click", &prevented) == OS64_JS_OK, "attribute handler on an unwrapped node");
    dom_script(&f, LOG_IS("'scoped function true'"), "handler-scope.js");
    check(host_dispatch(&f, "field", "click", &prevented) == OS64_JS_OK, "form-owned control's handler");
    dom_script(&f, LOG_IS("'function'"), "handler-form-scope.js");
    check(host_dispatch(&f, "broken", "click", &prevented) == OS64_JS_EXCEPTION, "a handler that does not compile is reported");
    check(host_dispatch(&f, "broken", "click", &prevented) == OS64_JS_OK, "a failed handler stays absent until it changes");
    check(host_dispatch(&f, "escape", "click", &prevented) == OS64_JS_EXCEPTION, "a body that closes the wrapper is refused");
    check(host_dispatch(&f, "falsy", "click", &prevented) == OS64_JS_OK && prevented, "return false cancels");
    dom_script(&f, DOM_ASSERT LOG_IS("''")
        "{const b=document.getElementById('broken');assert(b.onclick===null,'failed handler reads null');"
        "b.setAttribute('onclick',\"log.push('fixed')\");}",
        "handler-fix.js");
    check(host_dispatch(&f, "broken", "click", &prevented) == OS64_JS_OK, "a changed attribute compiles again");
    dom_script(&f, DOM_ASSERT LOG_IS("'fixed'")
        "{const b=document.getElementById('broken');b.removeAttribute('onclick');}",
        "handler-removed-setup.js");
    check(host_dispatch(&f, "broken", "click", &prevented) == OS64_JS_OK, "removed attribute dispatch");
    dom_script(&f, DOM_ASSERT LOG_IS("''")
        "{const s=document.getElementById('scoped');assert(typeof s.onclick==='function','compiled handler readable');"
        "const order=document.getElementById('outer');order.addEventListener('click',()=>log.push('before'));"
        "order.setAttribute('onclick',\"log.push('attribute')\");order.addEventListener('click',()=>log.push('after'));"
        "order.onclick=function(){log.push('property '+(this===order));return false};}",
        "handler-order-setup.js");
    check(host_dispatch(&f, "outer", "click", &prevented) == OS64_JS_OK && prevented,
          "a property handler's false cancels");
    dom_script(&f, DOM_ASSERT LOG_IS("'before|property true|after'")
        "{const order=document.getElementById('outer');order.addEventListener('click',()=>false);order.onclick=null;"
        "assert(order.onclick===null,'null removes the handler');order.setAttribute('onclick','log.push(1)');"
        "assert(typeof order.onclick==='function','a later attribute replaces a property');}",
        "handler-order.js");
    check(host_dispatch(&f, "outer", "click", &prevented) == OS64_JS_OK && !prevented,
          "a listener's false cancels nothing");
    dom_script(&f, DOM_ASSERT LOG_IS("'before|1|after'")
        "assert(typeof window.onload==='function'&&document.body.onload===window.onload,'body onload is window\\'s');",
        "handler-body.js");
    check(os64_dom_listens(f.binding, "load"), "body onload attribute counts as a load listener");
    os64_dom_event_t load = plain_event("load", false, false);
    check(os64_dom_dispatch(f.binding, NULL, &load, &prevented, &outcome) == OS64_JS_OK, "load at window");
    dom_script(&f, DOM_ASSERT LOG_IS("'body onload true true'")
        "{let fired=0;window.addEventListener('load',()=>fired++);"
        "document.body.onload=()=>log.push('replaced');assert(window.onload===document.body.onload);"
        "window.dispatchEvent(new Event('load'));assert(fired===1,'load listener on window');}",
        "handler-body-replace.js");
    dom_script(&f, LOG_IS("'replaced'"), "handler-body-replaced.js");
    // A handler is a callback function, not an EventListener: one holding an
    // object that cannot be called is kept, and invoking it does nothing,
    // its handleEvent never read and nothing thrown (WebIDL's
    // [LegacyTreatNonObjectAsNull]), on script's dispatch and the host's.
    dom_script(&f, DOM_ASSERT
        "{const o=document.getElementById('outer'),lure={get handleEvent(){log.push('looked up');return()=>log.push('called')}};"
        "o.onclick=null;o.onmouseenter=lure;assert(o.onmouseenter===lure,'a non-callable object is kept');"
        "o.dispatchEvent(new MouseEvent('mouseenter'));o.onclick=lure;}",
        "handler-noncallable.js");
    check(host_dispatch(&f, "outer", "click", &prevented) == OS64_JS_OK && !prevented,
          "a host event at a non-callable handler is no error");
    dom_script(&f, LOG_IS("'before|after'"), "handler-noncallable-ignored.js");
    fixture_free(&f);
}

/* Window predates the body: a load listener a head script added runs before
 * the body's onload, and one added after the body was parsed runs after it. */
static void dom_event_window_order_cases(void)
{
    os64_html_options_t html_options = os64_html_options_default();
    html_options.charset = "utf-8";
    html_options.scripting = true;
    os64_html_parser_t *parser = os64_html_parser_new(&html_options);
    /* The parser reads its first 1024 bytes for an encoding before it parses
     * any, so a comment carries the head's script past that window. */
    char head[1400];
    snprintf(head, sizeof(head), "<!doctype html><!-- %01200d --><html><head><script>1</script>", 0);
    const char body[] = "</head><body onload=\"log.push('attribute')\"><script>2</script><p>x</p></body></html>";
    check(parser && os64_html_parser_feed(parser, head, strlen(head)) == OS64_HTML_SCRIPT, "parse stops in head");
    DomFixture f = {0};
    f.document = os64_html_parser_document(parser);
    f.state = os64_page_state_create(f.document, 0);
    os64_js_config_t config = fixture_config();
    f.runtime = create_fixture(&config);
    os64_js_outcome_t outcome;
    f.binding = os64_dom_create(f.runtime, f.document, f.state, NULL, &outcome);
    if (!fixture_ready(&f)) { os64_html_parser_destroy(parser); return; }
    dom_script(&f, "globalThis.log=[];window.addEventListener('load',()=>log.push('head listener'))", "window-head.js");
    int64_t r = os64_html_parser_resume(parser);
    if (r == OS64_HTML_OK) r = os64_html_parser_feed(parser, body, strlen(body));
    check(r == OS64_HTML_SCRIPT, "parse stops in body");
    dom_script(&f, "window.addEventListener('load',()=>log.push('body listener'))", "window-body.js");
    while (os64_html_parser_resume(parser) == OS64_HTML_SCRIPT) {}
    bool prevented;
    os64_dom_event_t load = plain_event("load", false, false);
    check(os64_dom_dispatch(f.binding, NULL, &load, &prevented, &outcome) == OS64_JS_OK, "load at window");
    dom_script(&f, DOM_ASSERT "assert(log.join()==='head listener,attribute,body listener',log.join())",
               "window-order.js");
    os64_dom_drain(f.binding);
    os64_js_destroy(f.runtime);
    os64_dom_free(f.binding);
    os64_page_state_free(f.state);
    os64_html_document_free(os64_html_parser_finish(parser));
    check(live == 0 && dom_live == 0, "window order fixture releases everything");
}

static void dom_event_listens_cases(void)
{
    DomFixture f = event_fixture("<!doctype html><body><p id=p>quiet</p></body>", "http://example.test/");
    if (!fixture_ready(&f)) return;
    bool prevented = true;
    os64_js_outcome_t outcome;
    check(!os64_dom_listens(f.binding, "mousemove") && !os64_dom_listens(f.binding, "click"),
          "a page with no handlers listens to nothing");
    os64_dom_event_t move = plain_event("mousemove", true, false);
    size_t engine = attempts, binding = dom_attempts;
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "p"), &move, &prevented, &outcome) == OS64_JS_OK &&
          !prevented && attempts == engine && dom_attempts == binding,
          "an event nobody hears allocates nothing and enters no engine");
    dom_script(&f, "globalThis.moves=0;const h=()=>moves++;document.addEventListener('mousemove',h);globalThis.h=h;",
               "listens-add.js");
    check(os64_dom_listens(f.binding, "mousemove"), "a listener is heard");
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "p"), &move, &prevented, &outcome) == OS64_JS_OK,
          "a heard mousemove dispatches");
    dom_script(&f, DOM_ASSERT "assert(moves===1);document.removeEventListener('mousemove',h);", "listens-remove.js");
    check(!os64_dom_listens(f.binding, "mousemove"), "a removed listener is no longer heard");
    dom_script(&f, "document.getElementById('p').setAttribute('onmouseover','1')", "listens-attribute.js");
    check(os64_dom_listens(f.binding, "mouseover"), "a handler attribute set by a verb is heard");
    dom_script(&f, "document.getElementById('p').removeAttribute('onmouseover');document.onkeydown=()=>{}",
               "listens-attribute-removed.js");
    check(!os64_dom_listens(f.binding, "mouseover") && os64_dom_listens(f.binding, "keydown"),
          "a removed attribute is not heard; a property is");
    os64_dom_event_t key = plain_event("keydown", true, true);
    key.kind = OS64_DOM_EVENT_KEY;
    key.key = "a";
    key.key_code = 65;
    key.shift = true;
    dom_script(&f, "globalThis.keys=[];document.onkeydown=e=>{keys.push(e.key,e.keyCode,e.which,e.shiftKey,e.isTrusted)}",
               "listens-key-setup.js");
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "p"), &key, &prevented, &outcome) == OS64_JS_OK,
          "a key event dispatches");
    dom_script(&f, DOM_ASSERT "assert(keys.join()==='a,65,65,true,true',keys.join())", "listens-key.js");
    os64_dom_event_t over = plain_event("mouseover", true, true);
    over.kind = OS64_DOM_EVENT_MOUSE;
    over.client_x = 7;
    over.client_y = 9;
    over.related = f.document->body;
    dom_script(&f, "globalThis.mouse=[];document.onmouseover=e=>{mouse.push(e.clientX,e.clientY,e.button,e.which,e.relatedTarget===document.body)}",
               "listens-mouse-setup.js");
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "p"), &over, &prevented, &outcome) == OS64_JS_OK,
          "a mouse event dispatches");
    dom_script(&f, DOM_ASSERT "assert(mouse.join()==='7,9,0,1,true',mouse.join())", "listens-mouse.js");
    fixture_free(&f);
}

/* 0f's P8: a host event is the UI event its kind names, its fields the
 * record's (no own properties), with the switch on; with it off a mouse or
 * key event is an Event with its fields as data, as before, and the kinds
 * P8 added are plain Events. */
static void dom_ui_host_cases(void)
{
    static const char kPage[] = "<!doctype html><body><p id=p>ui</p><form id=f><button id=b>go</button></form></body>";
    DomFixture f = event_fixture(kPage, "http://example.test/");
    if (!fixture_ready(&f)) return;
    dom_script(&f, "globalThis.seen=[];for(const t of ['mousedown','keypress','focus','input','submit','change'])"
                   "document.addEventListener(t,e=>seen.push(e),true);", "ui-host-setup.js");
    os64_js_outcome_t outcome;
    bool prevented = false;
    os64_html_node_t *p = native_id(f.document->document, "p");
    os64_html_node_t *button = native_id(f.document->document, "b");
    os64_dom_event_t down = plain_event("mousedown", true, true);
    down.kind = OS64_DOM_EVENT_MOUSE;
    down.client_x = 3;
    down.client_y = 4;
    down.page_coordinates = true;
    down.page_x = 13;
    down.page_y = 104;
    down.screen_x = 30;
    down.screen_y = 40;
    down.button = 2;
    down.buttons = 2;
    down.detail = 1;
    down.ctrl = true;
    os64_dom_event_t press = plain_event("keypress", true, true);
    press.kind = OS64_DOM_EVENT_KEY;
    press.key = "a";
    press.key_code = 97;
    press.char_code = 97;
    press.alt = true;
    os64_dom_event_t focus = plain_event("focus", false, false);
    focus.kind = OS64_DOM_EVENT_FOCUS;
    focus.related = button;
    os64_dom_event_t input = plain_event("input", true, false);
    input.kind = OS64_DOM_EVENT_INPUT;
    os64_dom_event_t submit = plain_event("submit", true, true);
    submit.kind = OS64_DOM_EVENT_SUBMIT;
    submit.related = button;
    os64_dom_event_t change = plain_event("change", true, false);
    os64_dom_event_t *all[] = {&down, &press, &focus, &input, &submit, &change};
    os64_html_node_t *at[] = {p, p, button, p, native_id(f.document->document, "f"), p};
    bool dispatched = true;
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++)
        dispatched = dispatched && os64_dom_dispatch(f.binding, at[i], all[i], &prevented, &outcome) == OS64_JS_OK;
    check(dispatched, "ui host: every kind dispatches");
    dom_script(&f, DOM_ASSERT
        "const [m,k,fo,i,s,c]=seen;assert(seen.length===6,'six');"
        "const get=Object.getOwnPropertyDescriptor(new Event('x'),'isTrusted').get;"
        "for(const e of seen)assert(Object.keys(e).join()==='isTrusted'&&e.isTrusted&&"
        "Object.getOwnPropertyDescriptor(e,'isTrusted').get===get,e.type+': isTrusted its one own property, trusted');"
        "assert(m.constructor===MouseEvent&&m.view===window&&m.detail===1&&m.clientX===3&&m.clientY===4&&"
        "m.x===3&&m.y===4&&m.pageX===13&&m.pageY===104&&m.screenX===30&&m.screenY===40&&m.button===2&&"
        "m.buttons===2&&m.which===3&&m.ctrlKey&&!m.shiftKey&&m.getModifierState('Control')&&"
        "m.relatedTarget===null,'mouse');"
        "assert(k.constructor===KeyboardEvent&&k.key==='a'&&k.code===''&&k.keyCode===97&&k.charCode===97&&"
        "k.which===97&&k.altKey&&!k.ctrlKey&&k.location===0&&!k.repeat&&k.view===window&&k.detail===0,'key');"
        "assert(fo.constructor===FocusEvent&&fo.relatedTarget===document.getElementById('b')&&fo.view===window,'focus');"
        "assert(i.constructor===InputEvent&&i.data===null&&i.inputType===''&&!i.isComposing,'input');"
        "assert(s.constructor===SubmitEvent&&s.submitter===document.getElementById('b')&&!('view' in s),'submit');"
        "assert(c.constructor===Event,'change is an Event');",
        "ui-host.js");
    /* A host's click is the host's to act on: its dispatch activates
     * nothing, where a script's MouseEvent click would tick the box. */
    dom_script(&f, "var box=document.createElement('input');box.type='checkbox';box.id='box';"
                   "document.body.append(box);box.onclick=()=>{};", "ui-host-click-setup.js");
    os64_dom_event_t click = plain_event("click", true, true);
    click.kind = OS64_DOM_EVENT_MOUSE;
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "box"), &click, &prevented, &outcome) ==
          OS64_JS_OK, "ui host: a click dispatches");
    dom_script(&f, DOM_ASSERT "assert(!document.getElementById('box').checked,'the host ticks its own boxes')",
               "ui-host-click.js");
    /* Chrome 159 (kit frames-f3/click, the c1 capture's T15, button and
     * which rows, and chrome_c1_submit.txt): a window's own focus and blur
     * are plain Events, whatever kind the host names; a host's submit is
     * composed with a submitter and not without; a host button of -1 (none)
     * reads which 0, MouseEvent's button 0 and PointerEvent's -1. */
    fixture_free(&f);
    f = event_fixture_with(kPage, "http://example.test/", true, true);
    if (!fixture_ready(&f)) return;
    p = native_id(f.document->document, "p");
    button = native_id(f.document->document, "b");
    submit.related = button;
    dom_script(&f, "globalThis.win=[];for(const t of ['focus','blur'])addEventListener(t,e=>{if(e.target===window)"
                   "win.push(e.type+' '+e.constructor.name+' '+e.composed+' '+e.bubbles+' '+e.cancelable+' '+e.isTrusted)});"
                   "globalThis.subs=[];document.addEventListener('submit',e=>{subs.push(e.composed);e.preventDefault()});"
                   "globalThis.btns=[];for(const t of ['mousemove','pointermove'])"
                   "document.addEventListener(t,e=>btns.push(e.type+' '+e.button+' '+e.which+' '+e.buttons));",
               "ui-host-chrome-setup.js");
    os64_dom_event_t wfocus = plain_event("focus", false, false), wblur = plain_event("blur", false, false);
    wfocus.kind = wblur.kind = OS64_DOM_EVENT_FOCUS;
    wfocus.related = button;
    os64_dom_event_t lone = plain_event("submit", true, true);
    lone.kind = OS64_DOM_EVENT_SUBMIT;
    os64_dom_event_t mmove = plain_event("mousemove", true, true), pmove = plain_event("pointermove", true, true);
    mmove.kind = OS64_DOM_EVENT_MOUSE;
    pmove.kind = OS64_DOM_EVENT_POINTER;
    mmove.button = pmove.button = -1;
    os64_html_node_t *form = native_id(f.document->document, "f");
    check(os64_dom_dispatch(f.binding, NULL, &wfocus, &prevented, &outcome) == OS64_JS_OK &&
          os64_dom_dispatch(f.binding, NULL, &wblur, &prevented, &outcome) == OS64_JS_OK &&
          os64_dom_dispatch(f.binding, form, &submit, &prevented, &outcome) == OS64_JS_OK &&
          os64_dom_dispatch(f.binding, form, &lone, &prevented, &outcome) == OS64_JS_OK &&
          os64_dom_dispatch(f.binding, p, &mmove, &prevented, &outcome) == OS64_JS_OK &&
          os64_dom_dispatch(f.binding, p, &pmove, &prevented, &outcome) == OS64_JS_OK,
          "ui host: Chrome's rows dispatch");
    dom_script(&f, DOM_ASSERT
        "assert(win.join()==='focus Event false false false true,blur Event false false false true',"
        "'a window\\'s focus and blur are plain Events: '+win);"
        "assert(subs.join()==='true,false','a host submit is composed with a submitter only: '+subs);"
        "assert(btns.join()==='mousemove 0 0 0,pointermove -1 0 0','no button: '+btns);"
        /* A script's submission composes the same way, and its activation's
         * input is composed and change is not (the c1 capture's T6 rows). */
        "var b=document.getElementById('b'),form=document.getElementById('f');subs.length=0;"
        "b.click();form.requestSubmit();form.requestSubmit(b);"
        "assert(subs.join()==='true,false,true','a script\\'s submit is composed with a submitter only: '+subs);"
        "var box=document.createElement('input');box.type='checkbox';document.body.append(box);var made=[];"
        "for(const t of ['input','change'])box.addEventListener(t,e=>made.push(t+' '+e.composed));box.click();"
        "assert(made.join()==='input true,change false','a checkbox\\'s input is composed, its change not: '+made);"
        "var resets=[];form.addEventListener('reset',e=>resets.push(e.composed));form.reset();"
        "assert(resets.join()==='false','a reset is not composed');",
        "ui-host-chrome.js");
    fixture_free(&f);

    f = event_fixture_switched(kPage, "http://example.test/", false);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "globalThis.seen=[];for(const t of ['mousedown','keypress','focus','input','submit'])"
                   "document.addEventListener(t,e=>seen.push(e),true);", "ui-host-off-setup.js");
    p = native_id(f.document->document, "p");
    button = native_id(f.document->document, "b");
    focus.related = submit.related = button;
    at[2] = button;
    at[4] = native_id(f.document->document, "f");
    dispatched = true;
    for (size_t i = 0; i < 5; i++)
        dispatched = dispatched && os64_dom_dispatch(f.binding, i == 2 || i == 4 ? at[i] : p, all[i], &prevented,
                                                     &outcome) == OS64_JS_OK;
    check(dispatched, "ui host, switch off: every kind dispatches");
    dom_script(&f, DOM_ASSERT
        "const [m,k,fo,i,s]=seen;assert(seen.length===5,'five');"
        "for(const e of seen)assert(Object.getPrototypeOf(e)===Event.prototype,e.type+': an Event');"
        "assert(m.hasOwnProperty('clientX')&&m.clientX===3&&m.which===3&&m.ctrlKey&&!('detail' in m)&&"
        "!('buttons' in m)&&!('view' in m),'mouse: its fields as data, as before');"
        "assert(k.hasOwnProperty('key')&&k.keyCode===97&&!('code' in k),'key: its fields as data');"
        "for(const e of [fo,i,s])assert(Object.keys(e).join()==='isTrusted'&&!('relatedTarget' in e)&&!('submitter' in e),"
        "e.type+': a plain Event');",
        "ui-host-off.js");
    fixture_free(&f);
}

/* isTrusted is [LegacyUnforgeable]: every event holds it as an own
 * accessor, enumerable and not configurable, with the realm's one getter,
 * and Event.prototype does not. The rows are the reference capture's
 * dom.eventCtors for the interfaces libdom has, and the descriptor is
 * Chrome 159's. */
static void dom_event_trusted_cases(void)
{
    DomFixture f = event_fixture("<!doctype html><body><p id=p>trusted</p></body>", "https://example.test/t.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, DOM_ASSERT
        "function row(e){return 'isTrusted='+e.isTrusted+' own='+Object.getOwnPropertyNames(e).join()}"
        "for(const C of [Event,MouseEvent,KeyboardEvent,PointerEvent,WheelEvent,InputEvent,FocusEvent,"
        "CompositionEvent,UIEvent,CustomEvent])"
        "assert(row(new C('x'))==='isTrusted=false own=isTrusted',C.name+': '+row(new C('x')));"
        "const d=Object.getOwnPropertyDescriptor(new Event('x'),'isTrusted');"
        "assert(d.enumerable&&!d.configurable&&d.set===undefined&&!('value' in d),'the descriptor');"
        "assert(d.get.name==='get isTrusted'&&d.get.length===0&&!('prototype' in d.get),'the getter');"
        "assert(Object.getOwnPropertyDescriptor(Event.prototype,'isTrusted')===undefined&&"
        "!Event.prototype.hasOwnProperty('isTrusted'),'not on Event.prototype');"
        "function same(e,what){assert(Object.getOwnPropertyDescriptor(e,'isTrusted').get===d.get,what)}"
        "same(new Event('y'),'one getter for every event');same(new KeyboardEvent('k'),'and every interface');"
        "same(document.createEvent('Event'),'createEvent');same(document.createEvent('MouseEvent'),'createEvent MouseEvent');"
        "class Mine extends Event{};same(new Mine('m'),'a script\\'s subclass');"
        "assert(d.get.call(new Event('z'))===false,'the getter answers for another event');"
        "let threw=false;try{d.get.call({})}catch(e){threw=e instanceof TypeError}assert(threw,'and throws for a non-event');"
        "const e=new Event('s');"
        "assert((function(){'use strict';try{delete e.isTrusted;return false}catch(x){return x instanceof TypeError}})(),"
        "'it cannot be deleted');"
        "assert((function(){'use strict';try{e.isTrusted=true;return false}catch(x){return x instanceof TypeError}})()&&"
        "e.isTrusted===false,'or set');"
        "assert(!Reflect.defineProperty(e,'isTrusted',{value:true}),'or redefined');"
        "const keys=[];for(const k in new Event('f'))keys.push(k);assert(keys[0]==='isTrusted'&&keys[1]==='type',"
        "'for-in reaches it first: '+keys.slice(0,2));",
        "trusted: an own accessor on every event");
    os64_js_outcome_t outcome;
    bool prevented = false;
    os64_dom_event_t key = plain_event("keydown", true, true);
    key.kind = OS64_DOM_EVENT_KEY;
    key.key = "a";
    dom_script(&f, "globalThis.heard=null;document.onkeydown=e=>{heard=e}", "trusted-setup.js");
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "p"), &key, &prevented, &outcome) == OS64_JS_OK,
          "trusted: the host's key dispatches");
    dom_script(&f, DOM_ASSERT
        "const own=Object.getOwnPropertyDescriptor(heard,'isTrusted');"
        "assert(heard.isTrusted===true&&own.enumerable&&!own.configurable&&"
        "own.get===Object.getOwnPropertyDescriptor(new Event('x'),'isTrusted').get,'the host\\'s event, trusted');"
        "heard.initEvent('again',true,true);assert(heard.isTrusted===false,'initEvent untrusts it');",
        "trusted: the host's event");
    fixture_free(&f);
}

static void dom_timer_cases(void)
{
    DomFixture f = event_fixture("<!doctype html><body><p id=p>timers</p></body>", "http://example.test/t.html");
    if (!fixture_ready(&f)) return;
    os64_js_outcome_t outcome;
    check(os64_dom_timer_next(f.binding) == UINT64_MAX && !os64_dom_timer_fire(f.binding, UINT64_MAX - 1, &outcome),
          "no timers, nothing due");
    dom_script(&f, DOM_ASSERT "globalThis.log=[];"
        "const a=setTimeout(()=>log.push('a'),20),b=setTimeout((x,y)=>log.push('b'+x+y+(this===window)),10,'x','y');"
        "const c=setTimeout(\"log.push('c')\",10);const d=setTimeout(()=>log.push('d'),5);clearTimeout(d);"
        "assert(a===1&&b===2&&c===3&&d===4,'ids from 1');globalThis.n=0;"
        "globalThis.i=setInterval(()=>{log.push('i'+(++n));if(n===3)clearInterval(i)},7);"
        "setTimeout(()=>{throw Error('timer threw')},40);setTimeout(\"log.push('z')\",-5);",
        "timer-setup.js");
    check(os64_dom_timer_next(f.binding) == 1000, "a negative delay is zero");
    check(os64_dom_timer_fire(f.binding, 1000, &outcome) && outcome.status == OS64_JS_OK,
          "a string timer runs as a script");
    check(os64_dom_timer_next(f.binding) == 1007 && !os64_dom_timer_fire(f.binding, 1006, &outcome),
          "the earliest timer is next and nothing fires before it");
    uint64_t now = 1007;
    size_t fired = 0;
    while (os64_dom_timer_next(f.binding) <= 1060 && fired < 20) {
        now = os64_dom_timer_next(f.binding);
        event_clock = now;
        check(os64_dom_timer_fire(f.binding, now, &outcome), "a due timer fires");
        if (now == 1040) check(outcome.status == OS64_JS_EXCEPTION && strstr(outcome.message, "timer threw"),
                               "a timer that throws reports it");
        else check(outcome.status == OS64_JS_OK, "a timer runs as its own task");
        fired++;
    }
    check(os64_dom_timer_next(f.binding) == UINT64_MAX, "every timer has fired or been cleared");
    dom_script(&f, LOG_IS("'z|i1|bxytrue|c|i2|a|i3'"), "timer-order.js");
    dom_script(&f, DOM_ASSERT "let made=0;try{for(;;){setTimeout(()=>{},1000);made++}}catch(e){assert(e.name==='QuotaExceededError',e.name)}"
        "assert(made===4096,'cap '+made);", "timer-cap.js");
    check(os64_dom_registry_count(f.binding) >= 4096, "pending timers are registry values");
    fixture_free(&f);
}

/* Timers by where they were set (os64_dom_timer_sites): off, a fired timer
 * names no site; on, it names the function that set it, by name, file and
 * where it is defined, for a timeout and an interval alike, a string too;
 * the same function is one site however many timers it sets; past the table
 * every new one is one site; the binding's own timers name none; off again
 * forgets them. */
static void dom_timer_site_cases(void)
{
    DomFixture f = event_fixture("<!doctype html><body><p id=p>sites</p></body>", "http://example.test/t.html");
    if (!fixture_ready(&f)) return;
    os64_js_outcome_t outcome;
    dom_script(&f, "function early(){setTimeout(()=>{},1)}early();", "timer-sites-off.js");
    event_clock = 1001;
    check(os64_dom_timer_fire(f.binding, 1001, &outcome) && os64_dom_timer_site(f.binding) == NULL,
          "sites off: a fired timer names no site");
    check(os64_dom_timer_sites(f.binding, true), "sites on");
    dom_script(&f, "function arm(){setTimeout(()=>{},10)}\nfunction pulse(){globalThis.p=setInterval(()=>{},5)}"
                   "\nfunction text(){setTimeout('1',20)}\narm();arm();pulse();text();", "timer-sites.js");
    check(os64_dom_timer_fire(f.binding, 1006, &outcome) && os64_dom_timer_site(f.binding) != NULL &&
          strstr(os64_dom_timer_site(f.binding), "pulse at ") != NULL &&
          strstr(os64_dom_timer_site(f.binding), "timer-sites.js:2:") != NULL,
          "an interval names the function that set it, its file and the line it is defined on");
    const char *first = NULL;
    for (int k = 0; k < 2; k++) {
        check(os64_dom_timer_fire(f.binding, 1011, &outcome) && os64_dom_timer_site(f.binding) != NULL &&
              strstr(os64_dom_timer_site(f.binding), "arm at ") != NULL, "a timeout names its setter");
        if (k == 0) first = os64_dom_timer_site(f.binding);
        else check(os64_dom_timer_site(f.binding) == first, "one function that sets two timers is one site");
    }
    check(os64_dom_timer_fire(f.binding, 1011, &outcome) && os64_dom_timer_site(f.binding) != NULL &&
          strstr(os64_dom_timer_site(f.binding), "pulse at ") != NULL, "the interval again, the same site");
    check(os64_dom_timer_fire(f.binding, 1021, &outcome), "the string timer is due");
    while (os64_dom_timer_site(f.binding) != NULL && strstr(os64_dom_timer_site(f.binding), "pulse at ") != NULL)
        check(os64_dom_timer_fire(f.binding, 1021, &outcome), "the interval keeps its turns");
    check(os64_dom_timer_site(f.binding) != NULL && strstr(os64_dom_timer_site(f.binding), "text at ") != NULL,
          "a string timer names its setter too");
    // Each function kept alive, so no two share an address.
    dom_script(&f, "clearInterval(p);globalThis.kept=[];"
                   "for(let i=0;i<70;i++){const f=new Function('setTimeout(()=>{},1)');kept.push(f);f()}",
               "timer-sites-many.js");
    unsigned past = 0, named = 0;
    while (os64_dom_timer_next(f.binding) <= 2000 && named + past < 80) {
        check(os64_dom_timer_fire(f.binding, 2000, &outcome), "the many fire");
        const char *at = os64_dom_timer_site(f.binding);
        if (at != NULL && !strcmp(at, "a site past the table")) past++;
        else if (at != NULL) named++;
    }
    check(named == OS64_DOM_TIMER_SITES - 3 && past == 70 - (OS64_DOM_TIMER_SITES - 3),
          "the table keeps its first sites apart and the rest as one past it");
    check(!os64_dom_timer_fire(f.binding, 2000, &outcome) && os64_dom_timer_site(f.binding) == NULL,
          "a fire that ran nothing names no site");
    dom_script(&f, "function late(){setTimeout(()=>{},1)}late();", "timer-sites-late.js");
    check(os64_dom_timer_sites(f.binding, false), "sites off again");
    check(os64_dom_timer_fire(f.binding, 3000, &outcome) && os64_dom_timer_site(f.binding) == NULL,
          "off again, a timer set while they were on names none");
    /* The counts: with the sites off, nothing is counted but the live; on,
     * each set is an arm, and finds its place by walking past the timers
     * due before it. */
    os64_dom_timer_counts_t before, after;
    os64_dom_timer_counts(NULL, &before);
    check(before.live == 0 && before.arms == 0 && before.walked == 0, "timer counts: NULL reads zero");
    os64_dom_timer_counts(f.binding, &before);
    dom_script(&f, "globalThis.off=setTimeout(()=>{},10)", "timer-counts-off.js");
    os64_dom_timer_counts(f.binding, &after);
    check(after.live == before.live + 1 && after.arms == before.arms && after.walked == before.walked,
          "timer counts: the sites off, the list is not counted");
    dom_script(&f, "clearTimeout(off)", "timer-counts-clear.js");
    check(os64_dom_timer_sites(f.binding, true), "timer counts: the sites on");
    os64_dom_timer_counts(f.binding, &before);
    dom_script(&f, "setTimeout(()=>{},10);setTimeout(()=>{},20);setTimeout(()=>{},30);setTimeout(()=>{},5)",
               "timer-counts.js");
    os64_dom_timer_counts(f.binding, &after);
    check(before.live == 0 && after.live == 4 && after.arms - before.arms == 4 && after.walked - before.walked == 3,
          "timer counts: four set, each walking past those due before it");
    fixture_free(&f);
}

static void dom_navigation_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://example.test:8080/dir/page.html?q=1#top");
    if (!fixture_ready(&f)) return;
    os64_dom_navigation_t ask;
    check(!os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_NONE, "no ask yet");
    char resolved[OS64_DOM_URL_MAX];
    check(os64_dom_resolve(f.document,"file:///pages/local.html","app.js",resolved,sizeof(resolved)) &&
          !strcmp(resolved,"file:///pages/app.js"),"a local page's relative reference resolves beside it");
    dom_script(&f, DOM_ASSERT
        "assert(location.href==='http://example.test:8080/dir/page.html?q=1#top'&&String(location)===location.href);"
        "assert(location.protocol==='http:'&&location.host==='example.test:8080'&&location.hostname==='example.test');"
        "assert(location.port==='8080'&&location.pathname==='/dir/page.html'&&location.search==='?q=1');"
        "assert(location.hash==='#top'&&location.origin==='http://example.test:8080'&&document.location===location);"
        "assert(window.status==='');window.status='kept';assert(window.status==='kept');"
        "window.status=5;assert(window.status==='5');window.defaultStatus='ignored';assert(defaultStatus==='');"
        "throws('InvalidStateError',()=>document.write('x'));"
        "try{document.writeln('x')}catch(e){assert(e.message==='document.write after the parse has ended would replace the document, which this browser does not do',e.message)}"
        "location.href='first.html';location.assign('../second.html');",
        "navigation-location.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_URL &&
          !strcmp(ask.url, "http://example.test:8080/second.html") && !os64_dom_take_navigation(f.binding, &ask),
          "the last ask wins, resolved against the page, and is taken once");
    dom_script(&f, "location.replace('http://other.test/x')", "navigation-replace.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_REPLACE &&
          !strcmp(ask.url, "http://other.test/x"), "replace keeps an absolute address");
    dom_script(&f, "location.hash='next'", "navigation-hash.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_URL &&
          !strcmp(ask.url, "http://example.test:8080/dir/page.html?q=1#next"), "hash names a place in this page");
    dom_script(&f, "window.location='/root'", "navigation-assign-location.js");
    check(os64_dom_take_navigation(f.binding, &ask) && !strcmp(ask.url, "http://example.test:8080/root"),
          "assigning location navigates");
    dom_script(&f, "var b=document.createElement('base');b.setAttribute('href','http://assets.test/js/');"
        "document.head.appendChild(b);location.href='app.html'", "navigation-base.js");
    check(os64_dom_take_navigation(f.binding, &ask) && !strcmp(ask.url, "http://assets.test/js/app.html"),
          "a relative location resolves against the document's base, read as it is now");
    dom_script(&f, "location.hash='again'", "navigation-base-hash.js");
    check(os64_dom_take_navigation(f.binding, &ask) &&
          !strcmp(ask.url, "http://example.test:8080/dir/page.html?q=1#again"), "a hash stays in this page under a base");
    check(os64_dom_resolve(NULL, "http://example.test/a/b", "c", ask.url, sizeof(ask.url)) &&
          !strcmp(ask.url, "http://example.test/a/c"), "no document resolves against the document's address");
    check(os64_dom_resolve(f.document, "file:///pages/local.html", "app.js", ask.url, sizeof(ask.url)) &&
          !strcmp(ask.url, "http://assets.test/js/app.js"), "a local page with an absolute base resolves against the base");
    check(os64_dom_resolve(NULL, "file:///pages/local.html", "../lib/x.js", ask.url, sizeof(ask.url)) &&
          !strcmp(ask.url, "file:///lib/x.js"), "a local page resolves upward as its links do");
    check(os64_dom_resolve(NULL, "http://example.test/a/b?q#frag", "", ask.url, sizeof(ask.url)) &&
          !strcmp(ask.url, "http://example.test/a/b?q"), "an empty reference names the base without its fragment");
    dom_script(&f, "var b=document.getElementsByTagName('base')[0];b.parentNode.removeChild(b)", "navigation-base-gone.js");
    dom_script(&f, "history.back()", "navigation-back.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_HISTORY && ask.delta == -1,
          "history.back is a delta");
    dom_script(&f, "history.go(0)", "navigation-go.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_RELOAD, "go(0) reloads");
    dom_script(&f, "globalThis.log=[];document.getElementById('link').addEventListener('click',e=>log.push('link'));"
        "document.getElementById('link').click()", "navigation-link.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_FOLLOW &&
          ask.link != NULL && ask.link->href.url != NULL && ask.node == NULL &&
          !strcmp(ask.link->href.url, "http://example.test:8080/dir/next.html"), "a link's click asks to follow its address");
    os64_page_link_ask_free(ask.link);
    dom_script(&f, "document.getElementById('link').onclick=()=>false;document.getElementById('link').click()",
               "navigation-link-cancelled.js");
    check(!os64_dom_take_navigation(f.binding, &ask), "a cancelled click follows nothing");
    dom_script(&f, "document.getElementById('form').onsubmit=e=>{log.push('submit '+e.cancelable)};"
        "document.getElementById('go').click()", "navigation-submit-button.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_SUBMIT &&
          ask.node == native_id(f.document->document, "form") && ask.submitter == native_id(f.document->document, "go"),
          "a submit button's click fires submit and asks to send the form");
    if (ask.node) os64_html_release(f.document, ask.node);
    if (ask.submitter) os64_html_release(f.document, ask.submitter);
    dom_script(&f, "document.getElementById('form').onsubmit=()=>false;document.getElementById('go').click()",
               "navigation-submit-cancelled.js");
    check(!os64_dom_take_navigation(f.binding, &ask), "a cancelled submit sends nothing");
    dom_script(&f, "document.getElementById('form').submit()", "navigation-form-submit.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_SUBMIT && !ask.submitter,
          "form.submit() asks without a submit event");
    if (ask.node) os64_html_release(f.document, ask.node);
    dom_script(&f, DOM_ASSERT LOG_IS("'link|link|submit true'")
        "document.getElementById('form').onreset=()=>log.push('reset');document.getElementById('undo').click();"
        "document.getElementById('field').focus();",
        "navigation-reset.js");
    check(activations == 2 && activated_what == OS64_DOM_ACTIVATE_FOCUS &&
          activated_node == native_id(f.document->document, "field"), "reset and focus reach the host");
    dom_script(&f, DOM_ASSERT LOG_IS("'reset'")
        "{const t=document.getElementById('tick');t.addEventListener('change',()=>log.push('change '+t.checked));"
        "t.click();assert(t.checked,'click checks');t.onclick=()=>false;t.click();assert(t.checked,'a cancelled click puts it back');}"
        LOG_IS("'change true'"), "navigation-checkbox.js");
    dom_script(&f, "location.href='a.html'", "navigation-unclaimed.js");
    fixture_free(&f);
}

static void dom_script_flag_cases(void)
{
    DomFixture f = event_fixture("<!doctype html><body><div id=host></div>"
        "<script id=inline>1</script><script id=module type=module></script>"
        "<script id=vb type=text/vbscript></script><script id=lang language=JavaScript1.2></script>"
        "<script id=padded type=' text/javascript '></script><script id=map type=ImportMap></script>"
        "<script id=padded-module type=' module'></script><script id=padded-map type='importmap '></script>"
        "</body>", "http://example.test/");
    if (!fixture_ready(&f)) return;
    const os64_html_node_t *root = f.document->document;
    check(os64_dom_script_kind(native_id((os64_html_node_t *)root, "inline")) == OS64_DOM_SCRIPT_CLASSIC &&
          os64_dom_script_kind(native_id((os64_html_node_t *)root, "module")) == OS64_DOM_SCRIPT_MODULE &&
          os64_dom_script_kind(native_id((os64_html_node_t *)root, "vb")) == OS64_DOM_SCRIPT_NONE &&
          os64_dom_script_kind(native_id((os64_html_node_t *)root, "lang")) == OS64_DOM_SCRIPT_CLASSIC &&
          os64_dom_script_kind(native_id((os64_html_node_t *)root, "padded")) == OS64_DOM_SCRIPT_CLASSIC &&
          os64_dom_script_kind(native_id((os64_html_node_t *)root, "map")) == OS64_DOM_SCRIPT_IMPORTMAP &&
          os64_dom_script_kind(native_id((os64_html_node_t *)root, "padded-module")) == OS64_DOM_SCRIPT_NONE &&
          os64_dom_script_kind(native_id((os64_html_node_t *)root, "padded-map")) == OS64_DOM_SCRIPT_NONE &&
          os64_dom_script_kind(native_id((os64_html_node_t *)root, "host")) == OS64_DOM_SCRIPT_NONE,
          "script kinds follow HTML's type rules: a JavaScript type trimmed, module and importmap as written");
    const os64_html_node_t *inline_script = native_id((os64_html_node_t *)root, "inline");
    check(os64_dom_script_start(f.binding, inline_script) == 1 && os64_dom_script_start(f.binding, inline_script) == 0,
          "a script starts once");
    dom_script(&f, DOM_ASSERT
        "const host=document.getElementById('host');host.innerHTML='<script id=parsed>1<\\/script>';"
        "host.appendChild(document.getElementById('parsed'));"
        "const made=document.createElement('script');made.id='made';made.text='0';"
        "const other=document.createElement('script');other.text='0';"
        "other.setAttribute('type','module');const frag=document.createDocumentFragment();frag.appendChild(other);"
        "const detached=document.createElement('div');detached.appendChild(made);"
        "const plain=document.createElement('script');plain.text='0';"
        "frag.appendChild(plain);host.appendChild(frag);host.appendChild(detached);"
        "host.appendChild(made);document.body.appendChild(document.getElementById('inline'));"
        "globalThis.copy=made.cloneNode(true);host.appendChild(copy);",
        "script-flags.js");
    /* The fragment's module and its plain script, in tree order, then
     * `made`: a module is reported too, for the host to run or record
     * (MODERN_WEB.md § Slice 3). */
    check(connected_count == 3 && os64_dom_script_kind(connected_scripts[0]) == OS64_DOM_SCRIPT_MODULE &&
          os64_html_attr(connected_scripts[1], "id") == NULL &&
          os64_dom_script_kind(connected_scripts[1]) == OS64_DOM_SCRIPT_CLASSIC &&
          connected_scripts[2] == native_id((os64_html_node_t *)root, "made"),
          "connected scripts are reported once each, a module among them: innerHTML and started scripts are not");
    check(os64_dom_script_start(f.binding, connected_scripts[2]) == 0, "a reported script was marked started");
    /* The classic methods connect scripts as appendChild does, but
     * insertAdjacentHTML's and the HTML family's are born started; and the
     * dynamic loader's idiom (src set by property, then appended) connects
     * a src script. */
    dom_script(&f, DOM_ASSERT
        "host.insertAdjacentHTML('beforeend','<script id=adjacent>1<\\/script>');"
        "host.appendHTMLUnsafe('<script id=unsafe>1<\\/script>');"
        "const loader=document.createElement('script');loader.id='loader';loader.src='/cdn/orchestrate.js';"
        "document.head.append(loader);const after=document.createElement('script');after.id='after';after.text='0';"
        "host.after(after);",
        "script-mixins.js");
    /* type, defer and noModule reflect their attributes: a loader's
     * `type = 'module'` makes a module script. */
    dom_script(&f, DOM_ASSERT
        "const r=document.createElement('script');assert(r.type===''&&!r.defer&&!r.noModule,'unset');"
        "r.type='module';r.defer=true;r.noModule=true;"
        "assert(r.getAttribute('type')==='module'&&r.hasAttribute('defer')&&r.hasAttribute('nomodule'),'set');"
        "r.defer=false;r.noModule=false;assert(!r.hasAttribute('defer')&&!r.hasAttribute('nomodule'),'cleared');",
        "script-reflect.js");
    check(connected_count == 5 && connected_scripts[3] == native_id((os64_html_node_t *)root, "loader") &&
          os64_html_attr(connected_scripts[3], "src") != NULL &&
          connected_scripts[4] == native_id((os64_html_node_t *)root, "after"),
          "append and after connect scripts, a src set by property makes a src script, insertAdjacentHTML's and "
          "appendHTMLUnsafe's never run");
    fixture_free(&f);
}

static void dom_event_failure_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://example.test/");
    if (!fixture_ready(&f)) return;
    dom_script(&f, "globalThis.kept=null;globalThis.log=[];"
        "document.getElementById('inner').addEventListener('click',e=>{kept=e;Promise.resolve().then(()=>{for(;;){}})});"
        "setTimeout(()=>log.push('never'),10);document.addEventListener('click',()=>log.push('never'));",
        "failure-setup.js");
    bool prevented;
    os64_js_outcome_t outcome;
    os64_dom_event_t click_event = plain_event("click", true, true);
    dom_clock_step = 1000;
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "inner"), &click_event, &prevented, &outcome) ==
          OS64_JS_LIMIT && outcome.limit == OS64_JS_LIMIT_EXECUTION, "a listener's checkpoint that overruns ends the task");
    dom_clock_step = 0;
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "inner"), &click_event, &prevented, &outcome) ==
          OS64_JS_FAILED_RUNTIME, "nothing dispatches after the runtime failed");
    event_clock = 2000;
    check(os64_dom_timer_fire(f.binding, 2000, &outcome) && outcome.status == OS64_JS_FAILED_RUNTIME,
          "a timer of a failed runtime does not run");
    check(os64_dom_registry_count(f.binding) > 0, "a listener, a timer and a kept event are registry values");
    fixture_free(&f);
}

static void dom_write_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://example.test/");
    if (!fixture_ready(&f)) return;
    write_answer = OS64_HTML_SCRIPT;
    dom_script(&f, "document.write('a', 1, null, {toString(){return 'o'}});", "write-arguments.js");
    check(!strcmp(written, "a1nullo") && writes == 1, "write: every argument, as a string, joined, in one call");
    written[0] = '\0';
    dom_script(&f, "document.writeln(); document.writeln('x', 'y'); document.write();", "write-lines.js");
    check(!strcmp(written, "\nxy\n") && writes == 4 && last_write_length == 0,
          "writeln: a newline after its arguments, and with none; write() hands over nothing");
    written[0] = '\0';
    dom_script(&f, "document.write('caf\\u00e9 \\u0000 \\ud800');", "write-text.js");
    check(!strcmp(written, "caf\xc3\xa9 \xef\xbf\xbd \xef\xbf\xbd"),
          "write: UTF-8, a NUL and a lone surrogate as U+FFFD, before the host sees them");
    write_answer = OS64_HTML_TOO_LARGE;
    dom_script(&f, DOM_ASSERT "assert(document.write('x')===undefined);", "write-refused.js");
    write_answer = OS64_HTML_SCRIPT;
    size_t before = writes;
    dom_script(&f, DOM_ASSERT "assert(document.open()===document);document.close();assert(document.close()===undefined);",
               "write-open.js");
    check(writes == before + 1 && last_write_length == 0, "open: asks the host with an empty write, and answers the document");
    write_answer = OS64_HTML_BAD_ARGUMENT;
    dom_script(&f, DOM_ASSERT
        "const said='document.write after the parse has ended would replace the document, which this browser does not do';"
        "for(const f of [()=>document.write('x'),()=>document.writeln(),()=>document.open()]){"
        "let e=null;try{f()}catch(x){e=x}assert(e&&e.name==='InvalidStateError'&&e.message===said,String(e))}",
        "write-no-insertion-point.js");
    /* A timer is not the parser's script: the host has no insertion point to
     * give it, and the script hears so. */
    os64_js_outcome_t outcome;
    dom_script(&f, "setTimeout(()=>document.write('late'),10);", "write-timer.js");
    event_clock = 1010;
    check(os64_dom_timer_fire(f.binding, 1010, &outcome) && outcome.status == OS64_JS_EXCEPTION &&
              strstr(outcome.message, "would replace the document"),
          "write: from a timer, with no insertion point, throws");
    write_answer = OS64_HTML_SCRIPT;
    written[0] = '\0';
    before = writes;
    dom_script(&f, DOM_ASSERT "let big='x'.repeat(5*1024*1024);"
        "let e=null;try{document.write(big,big)}catch(x){e=x}assert(e&&e.name==='QuotaExceededError',String(e));",
        "write-budget.js");
    check(writes == before, "write: past the binding's budget, nothing is written");
    /* Every allocation of a write refused in turn: nothing written, nothing leaked. */
    size_t start = dom_attempts;
    dom_script(&f, "document.write('ab', 1)", "write-measure.js");
    size_t count = dom_attempts - start;
    for (size_t cut = 1; cut <= count; cut++) {
        before = writes;
        size_t target = dom_attempts + cut;
        cut_arm(&binding_cut, target);
        int ok = dom_script(&f, "try{document.write('ab',1);globalThis.refused=false}"
                                "catch(e){if(e.name!=='QuotaExceededError')throw e;globalThis.refused=true}",
                            "write-allocation-cut.js");
        cut_disarm(&binding_cut);
        dom_sweeps++;
        if (ok) dom_script(&f, DOM_ASSERT "assert(refused)", "write-allocation-caught.js");
        check(writes == before, "write: an allocation refused before the host is called writes nothing");
    }
    fixture_free(&f);
    /* A host with no parser (no write callback) has no insertion point. */
    f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, DOM_ASSERT "throws('InvalidStateError',()=>document.write('x'));"
                              "throws('InvalidStateError',()=>document.open());",
               "write-no-host.js");
    fixture_free(&f);
}
/* Re-entry and retained state: a redispatch keeps its veto, conversions that
 * run script cannot slip a timer past the quota, and a click on a clicking
 * element returns while a click on another still runs. */
static void dom_event_reentry_cases(void)
{
    DomFixture f=event_fixture(event_html,"http://example.test/review");
    if(!fixture_ready(&f))return;
    dom_script(&f,DOM_ASSERT
        "var t=document.getElementById('inner'),log=[];"
        "t.addEventListener('click',e=>{log.push('capture');e.stopPropagation()},true);"
        "t.addEventListener('click',()=>log.push('bubble'));"
        "t.dispatchEvent(new Event('click',{bubbles:true}));"
        "assert(log.join('|')==='capture','review target propagation: '+log);",
        "review-target-propagation.js");
    fixture_free(&f);
    f=event_fixture(event_html,"http://example.test/review");
    if(!fixture_ready(&f))return;
    dom_script(&f,DOM_ASSERT
        "var e=new Event('review',{cancelable:true});e.preventDefault();"
        "assert(!document.body.dispatchEvent(e)&&e.defaultPrevented,'review cancellation lost');",
        "review-retained-cancellation.js");
    fixture_free(&f);
    f=event_fixture(event_html,"http://example.test/review");
    if(!fixture_ready(&f))return;
    dom_script(&f,DOM_ASSERT
        "for(var i=0;i<4095;i++)setTimeout(()=>{},1000);"
        "throws('QuotaExceededError',()=>setTimeout(()=>{},{valueOf(){setTimeout(()=>{},1000);return 1000}}));",
        "review-timer-reentrant-quota.js");
    fixture_free(&f);
    f=event_fixture(event_html,"http://example.test/review");
    if(!fixture_ready(&f))return;
    dom_script(&f,DOM_ASSERT
        "for(var i=0;i<4095;i++)setTimeout(()=>{},1000);"
        "throws('QuotaExceededError',()=>setTimeout({toString(){setTimeout(()=>{},1000);return 'void 0'}},1000));",
        "review-timer-reentrant-source-quota.js");
    fixture_free(&f);
    f=event_fixture(event_html,"http://example.test/review");
    if(!fixture_ready(&f))return;
    dom_script(&f,DOM_ASSERT
        "var t=document.getElementById('inner'),n=0;t.onclick=()=>{if(++n===1)t.click()};t.click();"
        "assert(n===1,'review recursive click: '+n);",
        "review-click-in-progress.js");
    fixture_free(&f);
    f=event_fixture(event_html,"http://example.test/review");
    if(!fixture_ready(&f))return;
    dom_script(&f,DOM_ASSERT
        "var t=document.getElementById('inner'),b=document.body,log=[];"
        "b.onclick=e=>{if(e.target===b)log.push('body')};t.onclick=()=>{log.push('inner');b.click()};t.click();"
        "assert(log.join('|')==='inner|body','review nested click elsewhere: '+log);",
        "review-click-other-element.js");
    fixture_free(&f);
}
/* A script's address resolves as the document's own links do: libpage's
 * model is the oracle, over bases good, bad and opaque, on pages served,
 * local and blank. A malformed base is no base; an opaque one is a base
 * nothing relative resolves against. */
static void dom_resolve_matches_page(void)
{
    const char *url="http://example.test/dir/page.html";
    DomFixture f=event_fixture("<!doctype html><base href='http://'><p>page</p>",url);
    if(!fixture_ready(&f))return;
    char resolved[OS64_DOM_URL_MAX];
    os64_page_t *model=os64_page_build(f.document,url,NULL,f.state);
    check(model!=NULL && !strcmp(os64_page_base(model),url),"a malformed base: the document falls back to its own address");
    check(os64_dom_resolve(f.document,url,"app.js",resolved,sizeof(resolved)) &&
        !strcmp(resolved,"http://example.test/dir/app.js"),"a malformed base: a script resolves against the document");
    os64_page_free(model);
    fixture_free(&f);
    static const char *const bases[]={"http://","mailto:someone@example.test","http://cdn.test/a/",
        "HTTP://CDN.test:80/b/","sub/","","file:///assets/","../up/","https://x.test:443/p/q#frag",
        " http://cdn.test/a/ "," sub/ "};
    static const char *const pages[]={"http://example.test/dir/page.html","file:///pages/local.html","about:blank"};
    /* The oracle is a LINK in the same document: its href went through
     * every step a page's address does, the reference's own cleaning
     * included. A link's fragment comes back decoded, so the address is
     * compared without it and the fragment's presence beside it. */
    static const char *const refs[]={"app.js","../lib/x.js","/root.js","?q=1"," app.js ","a\tb\nc.js",
        "caf\xc3\xa9/\xc3\xbc.js","x.js#Sec tion","","#top","mailto:x@y.test","HTTP://Other.test:80/Z"};
    for(size_t b=0;b<sizeof(bases)/sizeof(bases[0]);b++)
        for(size_t p=0;p<sizeof(pages)/sizeof(pages[0]);p++) {
            char html[2048];
            int at=snprintf(html,sizeof(html),"<!doctype html><meta charset=utf-8><base href='%s'>",bases[b]);
            for(size_t r=0;r<sizeof(refs)/sizeof(refs[0]);r++)
                at+=snprintf(html+at,sizeof(html)-(size_t)at,"<a href='%s'>%zu</a>",refs[r],r);
            f=event_fixture(html,pages[p]);
            if(!fixture_ready(&f))return;
            model=os64_page_build(f.document,pages[p],NULL,f.state);
            for(int32_t i=0;model!=NULL && i<os64_page_nlinks(model);i++) {
                const os64_page_link_t *link=os64_page_link(model,i);
                const os64_html_node_t *text=link->node->first_child;
                size_t r=0;
                for(size_t k=0;text!=NULL && k<text->text_len;k++) r=r*10+(size_t)(text->text[k]-'0');
                const char *ref=os64_html_attr(link->node,"href")->value;
                char got[OS64_DOM_URL_MAX];
                bool w=link->href.url!=NULL;
                bool g=os64_dom_resolve(f.document,pages[p],ref,got,sizeof(got));
                char *hash=g?strchr(got,'#'):NULL;
                if(hash) *hash='\0';
                bool same=w==g && (!w || (strcmp(link->href.url,got)==0 && link->href.has_fragment==(hash!=NULL)));
                if(!same)
                    fprintf(stderr,"resolve differs: base '%s' page %s ref #%zu: link %s '%s', dom %s '%s'\n",
                            bases[b],pages[p],r,w?"ok":"refused",w?link->href.url:"",g?"ok":"refused",g?got:"");
                check(same,"a script's address resolves as the document's links do");
            }
            check(model!=NULL && os64_page_nlinks(model)>=8,"resolve oracle: the page builds with its links");
            os64_page_free(model);
            fixture_free(&f);
        }
}
/* composedPath (DOM § 2.9): the dispatch's path, innermost first, the
 * window last; the same to every listener on the path and to a host's
 * dispatch; empty outside a dispatch; the target alone for one that is no
 * node, the window alone for the window, and no window for a detached
 * tree; the path as the dispatch found it, its nodes kept, after a listener
 * has taken an ancestor no script ever held out of the tree; and a
 * listener a listener gave an ancestor no script had held, which runs. */
static void dom_event_path_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://example.test/dir/page.html?q=1#top");
    if (!fixture_ready(&f)) return;
    dom_script(&f, DOM_ASSERT "globalThis.log=[];"
        "globalThis.names=p=>p.map(n=>n===window?'window':n.id||n.nodeName).join(',');"
        "const link=document.getElementById('link');"
        "link.addEventListener('click',e=>log.push('t '+names(e.composedPath())));"
        "window.addEventListener('click',e=>log.push('w '+names(e.composedPath())));"
        "document.getElementById('outer').addEventListener('click',e=>log.push('o '+names(e.composedPath())),true);",
        "event-path-setup.js");
    bool prevented = true;
    check(host_dispatch(&f, "link", "click", &prevented) == OS64_JS_OK, "a host click with path readers");
    dom_script(&f, DOM_ASSERT
        "var full='link,inner,outer,BODY,HTML,#document,window';"
        LOG_IS("'o '+full+'|t '+full+'|w '+full")
        "var kept;document.getElementById('inner').addEventListener('ping',e=>{kept=e;log.push(names(e.composedPath()))});"
        "var ping=new Event('ping',{bubbles:true});link.dispatchEvent(ping);"
        LOG_IS("'link,inner,outer,BODY,HTML,#document,window'")
        "var after=kept.composedPath();assert(Array.isArray(after)&&after.length===0,'empty after the dispatch');"
        "assert(kept.composedPath()!==after,'a new array each time');"
        "assert(new Event('x').composedPath().length===0,'never dispatched');"
        "var t=new EventTarget();t.addEventListener('x',e=>log.push(e.composedPath().length+' '+(e.composedPath()[0]===t)));"
        "t.dispatchEvent(new Event('x'));" LOG_IS("'1 true'")
        "window.addEventListener('w',e=>log.push(names(e.composedPath())));window.dispatchEvent(new Event('w'));"
        LOG_IS("'window'")
        "var root=document.createElement('section'),leaf=root.appendChild(document.createElement('i'));"
        "leaf.addEventListener('d',e=>log.push(names(e.composedPath())));leaf.dispatchEvent(new Event('d'));"
        LOG_IS("'I,SECTION'")
        "throws('TypeError',()=>Event.prototype.composedPath.call({}));"
        /* Only `t` is ever wrapped: the listener takes it out, then empties
         * the box, which leaves its old ancestors a subtree nothing else
         * holds. */
        "var box=document.getElementById('outer');"
        "box.insertAdjacentHTML('beforeend','<section><div><b id=t></b></div></section>');"
        "var b=document.getElementById('t');"
        "b.addEventListener('gone',e=>{b.remove();box.textContent='';});"
        "b.addEventListener('gone',e=>log.push(names(e.composedPath())));"
        "b.dispatchEvent(new Event('gone'));"
        LOG_IS("'t,DIV,SECTION,outer,BODY,HTML,#document,window'")
        "assert(b.parentNode===null&&box.firstChild===null,'the tree as the listener left it');"
        /* `deep`'s ancestors are never wrapped before the dispatch reaches
         * them: the first listener gives its parent one as it bubbles by */
        "document.body.insertAdjacentHTML('beforeend','<div id=a><span><b id=deep>x</b></span></div>');"
        "var deep=document.getElementById('deep');"
        "deep.addEventListener('late',e=>e.composedPath()[1].addEventListener('late',()=>log.push('span')));"
        "deep.dispatchEvent(new Event('late',{bubbles:true}));"
        LOG_IS("'span'"),
        "event-path.js");
    fixture_free(&f);
}

/* An element's load and error as the host fires them for a sheet or a
 * script (LOAD_EVENTS.md): trusted, not bubbling, not cancelable. DOM's
 * "get the parent" stops a load at the document, so a capture listener on
 * document hears it and one on window does not; an error reaches window
 * too. The element's onload runs, and os64_dom_listener_calls counts what
 * ran, where os64_dom_listens says only that the page listens somewhere. */
static void dom_element_load_cases(void)
{
    DomFixture f = event_fixture("<!doctype html><html><head>"
        "<link id=sheet rel=stylesheet href=a.css media=print onload=\"log.push('onload '+this.media);this.media='all'\">"
        "</head><body><p id=para></p></body></html>", "http://example.test/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, DOM_ASSERT "globalThis.log=[];"
        "function mark(n){return e=>log.push(n+' '+e.type+' '+e.eventPhase+' '+e.bubbles+' '+e.cancelable+' '+e.isTrusted)}"
        "globalThis.dc=mark('dc');globalThis.db=mark('db');"
        "window.addEventListener('load',mark('wc'),true);window.addEventListener('error',mark('wc'),true);"
        "document.addEventListener('load',dc,true);document.addEventListener('error',dc,true);"
        "document.addEventListener('load',db);document.addEventListener('error',db);",
        "element-load-setup.js");
    bool prevented = true;
    os64_js_outcome_t outcome;
    os64_dom_event_t load = plain_event("load", false, false), error = plain_event("error", false, false);
    uint64_t calls = os64_dom_listener_calls(f.binding);
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "sheet"), &load, &prevented, &outcome) ==
              OS64_JS_OK && !prevented && os64_dom_listener_calls(f.binding) == calls + 2,
          "an element's load runs two listeners: document's capture and the element's onload");
    dom_script(&f, DOM_ASSERT LOG_IS("'dc load 1 false false true|onload print'")
        "assert(document.getElementById('sheet').getAttribute('media')==='all','link.media reflects');"
        "assert(document.getElementById('sheet').type==='','link.type reflects, empty when absent');",
        "element-load.js");
    calls = os64_dom_listener_calls(f.binding);
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "sheet"), &error, &prevented, &outcome) ==
              OS64_JS_OK && os64_dom_listener_calls(f.binding) == calls + 2,
          "an element's error runs window's capture listener and document's");
    dom_script(&f, LOG_IS("'wc error 1 false false true|dc error 1 false false true'"), "element-error.js");
    calls = os64_dom_listener_calls(f.binding);
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "para"), &error, &prevented, &outcome) ==
              OS64_JS_OK && os64_dom_listener_calls(f.binding) == calls + 2,
          "an error at an element with no handler of its own runs only the capture listeners");
    dom_script(&f, LOG_IS("'wc error 1 false false true|dc error 1 false false true'")
        "document.removeEventListener('load',dc,true);document.removeEventListener('load',db);",
        "element-quiet.js");
    calls = os64_dom_listener_calls(f.binding);
    check(os64_dom_listens(f.binding, "load") &&
              os64_dom_dispatch(f.binding, native_id(f.document->document, "para"), &load, &prevented, &outcome) ==
              OS64_JS_OK && os64_dom_listener_calls(f.binding) == calls,
          "a page that listens for load on window runs nothing for an element's load");
    dom_script(&f, LOG_IS("''"), "element-quiet-log.js");
    fixture_free(&f);
}

/* A script's click(), with the Modern Web on and off (two ways the event is
 * made, window.c click_activate): untrusted itself, and what its activation
 * fires is trusted. */
static void dom_event_script_click_cases(void)
{
    for (int classic = 0; classic < 2; classic++) {
        os64_dom_options_t options = os64_dom_default_options();
        options.modern = !classic;
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) { fixture_free(&f); return; }
        dom_script(&f, DOM_ASSERT
            "document.body.innerHTML='<input type=checkbox id=c>';const c=document.getElementById('c'),seen=[];"
            "for(const t of ['click','change'])c.addEventListener(t,e=>seen.push(t+' '+e.isTrusted));c.click();"
            "assert(c.checked&&seen.join()==='click false,change true',seen.join())",
            classic ? "script click: classic" : "script click: modern");
        fixture_free(&f);
    }
}

static void dom_event_cases(void)
{
    dom_resolve_matches_page();
    dom_event_dispatch_cases();
    dom_element_load_cases();
    dom_event_path_cases();
    dom_event_handler_cases();
    dom_event_window_order_cases();
    dom_event_listens_cases();
    dom_ui_host_cases();
    dom_event_trusted_cases();
    dom_event_script_click_cases();
    dom_event_reentry_cases();
    dom_timer_cases();
    dom_timer_site_cases();
    dom_navigation_cases();
    dom_write_cases();
    dom_script_flag_cases();
    dom_event_failure_cases();
}
#undef LOG_IS
#undef DOM_ASSERT
