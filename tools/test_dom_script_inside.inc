/* A CLASSIC INLINE SCRIPT A VERB CONNECTS RUNS INSIDE THE VERB
 * (docs/design/pending/SCRIPT_INSIDE.md). The host here answers RUN for
 * every classic script without `src`, as yonder does, and keeps what
 * script_ran tells it. Each case runs with and without the cluster's
 * settings (os64_dom_create_with_browser_jobs), which decide whether the
 * inner run goes through os64_js_realm_with_settings. Where the browsers
 * differ, the cases assert Chrome 159's answer, which is HTML's and the
 * WPT's (SCRIPT_INSIDE.md § The capture). */

#define INSIDE_PRELUDE "function assert(x,m){if(!x)throw Error(m||'assertion');}" \
    "function S(text,id){const s=document.createElement('script');if(id)s.id=id;s.text=text;return s}"

typedef struct {
    const os64_html_node_t *node;
    os64_js_status_t status;
    char message[96];
} InsideTold;

#define INSIDE_TOLD 256
static struct {
    os64_dom_t *depart;            /* alert('depart') departs this binding */
    os64_js_runtime_t *cancel;      /* alert('cancel') cancels this runtime, as a host may at any time */
    bool run_all;                  /* answer RUN for every script, as a host should not */
    size_t connected, ran, broken;
    InsideTold told[INSIDE_TOLD];   /* the first INSIDE_TOLD a fixture is told */
    InsideTold last;
    size_t failed;                  /* told a status other than OK */
    InsideTold last_failed;
    char alerted[256];              /* every alert's text, each followed by ',' */
} inside;

static os64_dom_script_answer_t inside_connected(void *opaque, const os64_html_node_t *script)
{
    check(opaque == &inside, "inside: the notice receives the host's context");
    inside.connected++;
    if (inside.run_all) return OS64_DOM_SCRIPT_RUN;
    return os64_dom_script_kind(script) == OS64_DOM_SCRIPT_CLASSIC && os64_html_attr(script, "src") == NULL
        ? OS64_DOM_SCRIPT_RUN : OS64_DOM_SCRIPT_TAKEN;
}

static void inside_ran(void *opaque, const os64_html_node_t *script, const os64_dom_script_ran_t *ran)
{
    check(opaque == &inside && ran != NULL && ran->message != NULL, "inside: script_ran is told a status and a message");
    inside.last.node = script;
    inside.last.status = ran->status;
    snprintf(inside.last.message, sizeof(inside.last.message), "%s", ran->message);
    if (inside.ran < INSIDE_TOLD) inside.told[inside.ran] = inside.last;
    if (ran->status != OS64_JS_OK) {
        inside.failed++;
        inside.last_failed = inside.last;
    }
    inside.ran++;
}

static void inside_broken(void *opaque, const char *sentence)
{
    (void)opaque; (void)sentence;
    inside.broken++;
}

static void inside_alert(void *opaque, const char *text, size_t length)
{
    (void)opaque;
    size_t used = strlen(inside.alerted);
    snprintf(inside.alerted + used, sizeof(inside.alerted) - used, "%.*s,", (int)length, text);
    if (inside.depart != NULL && length == 6 && !memcmp(text, "depart", 6)) {
        os64_js_outcome_t out;
        (void)os64_dom_depart(inside.depart, &out);
    }
    if (inside.cancel != NULL && length == 6 && !memcmp(text, "cancel", 6)) os64_js_cancel(inside.cancel);
}

static const char inside_html[] =
    "<!doctype html><html><head><title>inside</title><script id=p3>0</script></head>"
    "<body><div id=host></div></body></html>";

static os64_dom_options_t inside_options(const char *url)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.ranges = options.shadow_trees = true;
    options.url = url;
    options.now_ms = event_now;
    options.script_connected = inside_connected;
    options.script_ran = inside_ran;
    options.broken = inside_broken;
    options.alert = inside_alert;
    options.alert_opaque = &inside;
    options.host_opaque = &inside;
    return options;
}

static DomFixture inside_fixture(bool settings)
{
    DomFixture fixture = {0};
    os64_html_options_t html_options = os64_html_options_default();
    html_options.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&html_options);
    if (!parser) return fixture;
    os64_html_parser_feed(parser, inside_html, sizeof(inside_html) - 1);
    fixture.document = os64_html_parser_finish(parser);
    fixture.state = os64_page_state_create(fixture.document, 0);
    os64_js_config_t config = fixture_config();
    config.limits.jobs_per_turn = 100000;
    fixture.runtime = create_fixture(&config);
    os64_dom_options_t options = inside_options("http://example.test/page");
    os64_js_outcome_t outcome;
    if (fixture.runtime && fixture.state)
        fixture.binding = settings
            ? os64_dom_create_with_browser_jobs(fixture.runtime, fixture.document, fixture.state, &options, &outcome)
            : os64_dom_create(fixture.runtime, fixture.document, fixture.state, &options, &outcome);
    memset(&inside, 0, sizeof(inside));
    event_clock = 1000;
    return fixture;
}

/* The prelude, then `body` in a block of its own, so each case's
 * declarations are its own. */
static char *inside_source(const char *body)
{
    size_t length = strlen(INSIDE_PRELUDE) + strlen(body) + 3;
    char *source = malloc(length);
    if (source == NULL) abort();
    snprintf(source, length, "%s{%s}", INSIDE_PRELUDE, body);
    return source;
}

static int inside_run(DomFixture *f, const char *body, const char *name)
{
    char *source = inside_source(body);
    int ran = dom_script(f, source, name);
    free(source);
    return ran;
}

static bool inside_realm_run(os64_js_realm_t *realm, const char *body, const char *name)
{
    char *source = inside_source(body);
    bool ran = realm_script(realm, source, name);
    free(source);
    return ran;
}

/* A global of the primary realm read as data: no page code runs. */
static int64_t inside_global(DomFixture *f, const char *name)
{
    os64_js_outcome_t out;
    JSContext *ctx = os64_js_context(f->runtime, OS64_JS_ABI_ID, &out);
    if (ctx == NULL) return -1;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue value = JS_GetPropertyStr(ctx, global, name);
    int64_t answer = JS_IsNumber(value) ? (int64_t)JS_VALUE_GET_INT(value) : JS_IsUndefined(value) ? -2 : -3;
    JS_FreeValue(ctx, value);
    JS_FreeValue(ctx, global);
    return answer;
}

static void inside_verb_cases(bool settings)
{
    DomFixture f = inside_fixture(settings);
    if (!fixture_ready(&f)) return;
    const os64_html_node_t *root = f.document->document;
    /* c1: every verb that connects runs the script before it returns. */
    inside_run(&f,
        "const host=document.getElementById('host');"
        "function fresh(){host.textContent='';const a=document.createElement('i');host.append(a);return a}"
        "let n=0;function v(){n++;return S('globalThis.r'+n+'=1')}"
        "function ran(what){assert(globalThis['r'+n]===1,what)}"
        "let a=fresh();host.insertBefore(v(),a);ran('insertBefore');"
        "a=fresh();host.replaceChild(v(),a);ran('replaceChild');"
        "a=fresh();a.replaceWith(v());ran('replaceWith');"
        "a=fresh();a.after(v());ran('after');"
        "a=fresh();a.before(v());ran('before');"
        "host.prepend(v());ran('prepend');host.append(v());ran('append');host.appendChild(v());ran('appendChild');"
        "host.insertAdjacentElement('beforeend',v());ran('insertAdjacentElement');"
        "host.replaceChildren(v());ran('replaceChildren');"
        "const sh=document.createElement('div');host.append(sh);sh.attachShadow({mode:'open'}).appendChild(v());"
        "ran('a shadow root appendChild');"
        "const r=document.createRange();r.selectNodeContents(host);r.insertNode(v());ran('range insertNode');"
        "const frag=document.createDocumentFragment();frag.append(document.createElement('b'),v());host.append(frag);"
        "ran('a fragment');",
        "inside-verbs.js");
    bool all_ok = inside.ran == 13;
    for (size_t i = 0; i < inside.ran && i < INSIDE_TOLD; i++)
        all_ok = all_ok && inside.told[i].status == OS64_JS_OK && inside.told[i].message[0] == '\0';
    check(all_ok && inside.connected == 13 && inside.broken == 0,
          "inside c1: thirteen verbs, each script run inside it and told OK once");

    /* c2: no microtask runs inside the verb, and the queue stays FIFO. */
    inside_run(&f,
        "globalThis.log=[];queueMicrotask(()=>log.push('outer microtask'));"
        "document.body.append(S(`log.push('inner');queueMicrotask(()=>log.push('inner microtask'))`));"
        "log.push('after verb');assert(log.join()==='inner,after verb',log.join());",
        "inside-microtasks.js");
    inside_run(&f,
        "assert(log.join()==='inner,after verb,outer microtask,inner microtask',log.join());",
        "inside-microtasks-after.js");

    /* c3: currentScript is the inner script while it runs, and is put
     * back, not nulled: to the parser's script, and two deep to the outer
     * inner one. */
    os64_dom_set_current_script(f.binding, native_id((os64_html_node_t *)root, "p3"));
    inside_run(&f,
        "globalThis.seen=[];"
        "document.body.append(S(`seen.push(document.currentScript.id);"
        "document.body.append(S(\\`seen.push(document.currentScript.id)\\`,'i3c'));"
        "seen.push(document.currentScript.id)`,'i3b'));"
        "seen.push(document.currentScript&&document.currentScript.id);"
        "assert(seen.join()==='i3b,i3c,i3b,p3',seen.join());",
        "inside-current-script.js");
    check(f.binding->current_script == native_id((os64_html_node_t *)root, "p3"),
          "inside c3: the parser's script is current again after the verb");
    os64_dom_set_current_script(f.binding, NULL);
    inside_run(&f,
        "globalThis.seen=[];document.body.append(S(`seen.push(document.currentScript.id)`,'i3t'));"
        "assert(seen.join()==='i3t'&&document.currentScript===null,'from a timer: null after');",
        "inside-current-script-null.js");

    /* c4: what the inner script throws is the window's error event, at
     * once, while it is still currentScript; the verb does not throw. */
    os64_js_outcome_t taken;
    (void)os64_dom_take_report(f.binding, &taken);
    size_t told = inside.ran;
    inside_run(&f,
        "globalThis.log=[];globalThis.ev=null;"
        "addEventListener('error',e=>{log.push('error event');ev={line:e.lineno,file:e.filename,"
        "cur:document.currentScript&&document.currentScript.id,msg:e.message,err:e.error&&e.error.name}});"
        "log.push('before verb');let threw=false;"
        "try{document.body.append(S(`log.push('inner');throw new Error('c4 boom')`,'c4'))}catch(e){threw=true}"
        "log.push('after verb');assert(!threw,'the verb does not throw');"
        "assert(log.join()==='before verb,inner,error event,after verb',log.join());"
        "assert(ev.line===1&&ev.cur==='c4'&&ev.err==='Error'&&ev.file==='http://example.test/page'&&"
        "ev.msg.indexOf('c4 boom')>=0,JSON.stringify(ev));",
        "inside-throw.js");
    check(inside.ran == told + 1 && inside.told[told].status == OS64_JS_EXCEPTION &&
          strstr(inside.told[told].message, "c4 boom") != NULL,
          "inside c4: script_ran is told EXCEPTION with what it threw");
    check(os64_dom_take_report(f.binding, &taken) && !strcmp(taken.source_name, "inline script") &&
          strstr(taken.message, "c4 boom") != NULL,
          "inside c4: the binding's report names an inline script, not an event handler");
    inside_run(&f,
        "log=[];ev=null;let threw=false;"
        "try{document.body.append(S(`this is not js`,'c4b'))}catch(e){threw=true}"
        "assert(!threw&&log.join()==='error event'&&ev.line===1&&ev.cur==='c4b'&&ev.err==='SyntaxError',"
        "JSON.stringify(ev));",
        "inside-syntax-error.js");
    (void)os64_dom_take_report(f.binding, &taken);

    /* A catchable throw in one script does not stop the next of the verb. */
    inside_run(&f,
        "log=[];const fr=document.createDocumentFragment();"
        "fr.append(S(`throw new Error('first')`),S(`globalThis.second=1`));document.body.append(fr);"
        "assert(globalThis.second===1&&log.join()==='error event',log.join());",
        "inside-throw-then-next.js");
    (void)os64_dom_take_report(f.binding, &taken);

    /* c5a (Chrome's answer, the WPT's): a script an earlier one removed is
     * neither marked nor run; connected again later, it runs. */
    inside_run(&f,
        "log=[];const fr=document.createDocumentFragment();const b=S(`log.push('b ran')`,'b5a');"
        "fr.append(S(`log.push('a; b connected: '+document.getElementById('b5a').isConnected);"
        "document.getElementById('b5a').remove()`),b);"
        "document.body.append(fr);log.push('after verb');"
        "assert(log.join()==='a; b connected: true,after verb',log.join());"
        "document.body.append(b);assert(log.join()==='a; b connected: true,after verb,b ran','unmarked: '+log.join());",
        "inside-removed-later.js");
    /* c5b, c5c: append(a, b) and tree order. */
    inside_run(&f,
        "log=[];document.body.append(S(`log.push('a sees b '+document.getElementById('b5b').isConnected)`),"
        "S(`log.push('b')`,'b5b'));assert(log.join()==='a sees b true,b',log.join());"
        "log=[];const d=document.createElement('div');d.append(S(`log.push('deep first')`));"
        "const fr=document.createDocumentFragment();fr.append(d,S(`log.push('second')`));document.body.append(fr);"
        "assert(log.join()==='deep first,second',log.join());",
        "inside-order.js");
    /* c5d (Chrome's answer, HTML's order): a script an earlier one moved
     * runs inside that one's verb, once. */
    inside_run(&f,
        "log=[];const fr=document.createDocumentFragment();"
        "fr.append(S(`log.push('a moves b');document.head.append(document.getElementById('b5d'));log.push('a after move')`),"
        "S(`log.push('b ran')`,'b5d'));document.body.append(fr);log.push('after verb');"
        "assert(log.join()==='a moves b,b ran,a after move,after verb',log.join());",
        "inside-moved-later.js");
    /* c5e: a script that takes its own box out of the page. */
    inside_run(&f,
        "const box=document.createElement('div');box.id='box5e';const p=document.createElement('p');"
        "const q=S(`const box=document.getElementById('box5e');box.remove();document.head.append(box.firstChild)`);"
        "box.append(p,q);const back=document.body.appendChild(box);"
        "assert(back===box&&!box.isConnected&&q.parentNode===box&&p.parentNode===document.head,'own box');",
        "inside-own-box.js");

    /* c6: a script that connects a script: the nested one runs inside the
     * inner verb. */
    inside_run(&f,
        "document.body.append(S(`document.body.append(S('globalThis.n6=1'));globalThis.inner_saw=globalThis.n6`));"
        "assert(inner_saw===1&&globalThis.n6===1,'nested');",
        "inside-nested.js");

    /* c7: what never runs, and what runs once. */
    inside_run(&f,
        "log=[];const m=S(`log.push('m')`);document.body.append(m);document.head.append(m);"
        "assert(log.join()==='m','a started script runs once');"
        "log=[];const h=document.createElement('div');document.body.append(h);"
        "h.innerHTML='<script>log.push(\"ih\")</script>';document.body.append(h.firstChild);"
        "assert(log.length===0,'innerHTML never runs');"
        "const r=document.createRange();r.selectNodeContents(document.body);"
        "document.body.append(r.createContextualFragment('<script>log.push(\"ccf\")</script>'));"
        "assert(log.join()==='ccf','createContextualFragment runs');"
        "log=[];const d=document.implementation.createHTMLDocument('');const ds=d.createElement('script');"
        "ds.text='log.push(\"made\")';d.body.append(ds);document.body.append(ds);"
        "assert(log.length===0,'a made document\\'s script never runs');"
        "const o=S(`log.push('ours')`);d.body.append(o);document.body.append(o);"
        "assert(log.length===0,'ours through a made document');"
        "const t=document.createElement('template');t.innerHTML='<script>log.push(\"tpl\")</script>';"
        "document.body.append(t.content.cloneNode(true));document.body.append(document.importNode(t.content,true));"
        "assert(log.length===0,'a template clone and import');"
        "document.body.append(m.cloneNode(true));assert(log.length===0,'a clone of a started script');"
        "const t2=document.createElement('template');t2.content.append(m);"
        "document.body.append(t2.cloneNode(true).content);assert(log.length===0,'and of one in a template\\'s contents');"
        "const u=S(`log.push('u')`);document.body.append(u.cloneNode(true));"
        "assert(log.join()==='u','a clone of an unstarted script runs');",
        "inside-never.js");

    /* c8: an empty script with no src is neither marked nor told; with
     * whitespace it is (HTML's step 5 asks for the empty string). */
    size_t asked = inside.connected;
    inside_run(&f,
        "log=[];globalThis.e8=document.createElement('script');document.body.append(e8);",
        "inside-empty.js");
    check(inside.connected == asked, "inside c8: an empty script is not told");
    inside_run(&f,
        "e8.remove();e8.text=`log.push('e')`;assert(log.length===0,'out of the document, text runs nothing');"
        "document.body.append(e8);"
        "assert(log.join()==='e','an empty script was not marked: connected with text, it runs');"
        "e8.text=`log.push('e2')`;e8.src='x.js';assert(log.join()==='e','started: neither text nor src runs it');"
        "log=[];const w=S(' ');document.body.append(w);w.text=`log.push('w')`;w.remove();document.body.append(w);"
        "assert(log.length===0,'whitespace is not empty: marked');",
        "inside-empty-later.js");

    /* c10: from a listener, a promise job and a timer, the script has run
     * when the verb returns. */
    inside_run(&f,
        "globalThis.got=[];const t=document.getElementById('host');"
        "t.addEventListener('x',()=>{document.body.append(S('globalThis.c10l=1'));got.push(globalThis.c10l)});"
        "t.addEventListener('hosted',()=>{document.body.append(S('globalThis.c10h=1'));got.push(globalThis.c10h)});"
        "t.dispatchEvent(new Event('x'));"
        "Promise.resolve().then(()=>{document.body.append(S('globalThis.c10p=1'));got.push(globalThis.c10p)});"
        "setTimeout(()=>{document.body.append(S('globalThis.c10t=1'));got.push(globalThis.c10t)},0);",
        "inside-contexts.js");
    os64_js_outcome_t out;
    bool prevented;
    os64_dom_event_t hosted = plain_event("hosted", true, true);
    check(os64_dom_dispatch(f.binding, native_id((os64_html_node_t *)root, "host"), &hosted, &prevented, &out) ==
          OS64_JS_OK, "inside c10: a host dispatch whose listener connects a script");
    event_clock = 2000;
    check(os64_dom_timer_fire(f.binding, 2000, &out) && out.status == OS64_JS_OK, "inside c10: the timer fires");
    inside_run(&f, "assert(got.join()==='1,1,1,1',got.join());", "inside-contexts-after.js");

    /* c11: kinds that are not run inside the verb. */
    told = inside.ran;
    asked = inside.connected;
    inside_run(&f,
        "log=[];const tp=S(`log.push('tp')`);tp.type='text/plain';document.body.append(tp);"
        "assert(log.length===0,'text/plain');tp.type='';assert(log.length===0,'a type fixed in place');"
        "tp.remove();document.body.append(tp);assert(log.join()==='tp','fixed, then moved');"
        "const mo=S(`log.push('mo')`);mo.type='module';document.body.append(mo);"
        "const sr=document.createElement('script');sr.src='/x.js';document.body.append(sr);"
        "assert(log.join()==='tp','a module and a src script are the host\\'s');",
        "inside-kinds.js");
    check(inside.ran == told + 1 && inside.connected == asked + 3,
          "inside c11: the module and the src script are told and answered TAKEN, run nothing here");

    /* A host that answers RUN for a module or a src script runs nothing,
     * and is told so. */
    inside.run_all = true;
    told = inside.ran;
    inside_run(&f,
        "log=[];const mo=S(`log.push('mo')`);mo.type='module';document.body.append(mo);"
        "const sr=S(`log.push('sr')`);sr.src='/y.js';document.body.append(sr);"
        "assert(log.length===0,log.join());",
        "inside-misanswer.js");
    inside.run_all = false;
    check(inside.ran == told + 2 && inside.told[told].status == OS64_JS_BAD_ARGUMENT &&
          inside.told[told + 1].status == OS64_JS_BAD_ARGUMENT,
          "inside: RUN for a module or a src script runs nothing and is told BAD_ARGUMENT");

    /* With no turn open (the engine entered without one), nothing runs:
     * the host hears a broken rule and BUSY. */
    told = inside.ran;
    size_t broken = inside.broken;
    {
        os64_js_outcome_t no;
        JSContext *ctx = os64_js_context(f.runtime, OS64_JS_ABI_ID, &no);
        static const char bare[] = "{const s=document.createElement('script');s.text='globalThis.noturn=1';"
                                   "document.body.append(s)}";
        JSValue v = JS_Eval(ctx, bare, sizeof(bare) - 1, "inside-no-turn.js", JS_EVAL_TYPE_GLOBAL);
        check(!JS_IsException(v), "inside no turn: the verb returns");
        JS_FreeValue(ctx, v);
    }
    check(inside.broken == broken + 1 && inside.ran == told + 1 && inside.told[told].status == OS64_JS_BUSY &&
          inside_global(&f, "noturn") == -2,
          "inside no turn: the script does not run, the host hears a broken rule and BUSY");
    inside.broken = broken;

    /* Range insertNode: a script that empties the range's container makes
     * insertNode throw IndexSizeError or leaves a valid point; it never
     * corrupts (DEBTS.md). */
    inside_run(&f,
        "const host=document.getElementById('host');host.textContent='';"
        "host.append(document.createElement('a'),document.createElement('b'));"
        "const r=document.createRange();r.setStart(host,2);r.setEnd(host,2);let threw=null;"
        "try{r.insertNode(S(`document.getElementById('host').textContent=''`))}catch(e){threw=e.name}"
        "assert(threw===null||threw==='IndexSizeError',String(threw));"
        "function len(n){return n.nodeType===1||n.nodeType===9||n.nodeType===11?n.childNodes.length:n.length}"
        "assert(r.startOffset<=len(r.startContainer)&&r.endOffset<=len(r.endContainer),'a valid point');",
        "inside-range.js");

    /* Depth: a script that connects a copy of itself ends at the engine's
     * stack limit, an ordinary exception, and the levels above go on. */
    size_t failed = inside.failed;
    inside_run(&f,
        "globalThis.depth=0;"
        "document.body.append(S(`{depth++;let s=document.createElement('script');"
        "s.text=document.currentScript.text;document.body.append(s)}`));"
        "assert(depth>1,String(depth));",
        "inside-depth.js");
    check(inside.failed == failed + 1 && inside.last_failed.status == OS64_JS_EXCEPTION &&
          strstr(inside.last_failed.message, "stack overflow") != NULL,
          "inside depth: the deepest script fails with the engine's stack overflow, catchable, and every level "
          "above it runs to its end");
    (void)os64_dom_take_report(f.binding, &taken);
    check(inside.broken == 0, "inside: no rule found broken");
    fixture_free(&f);
}

/* A sticky failure in a script run inside the verb: the verb throws it,
 * nothing catches it, the scripts after it are neither marked nor run, the
 * outer's currentScript is back, every hold goes (the list of ten is the
 * allocated kind) and the host is told the sticky status. */
static void inside_sticky_cases(bool settings)
{
    DomFixture f = inside_fixture(settings);
    if (!fixture_ready(&f)) return;
    const os64_html_node_t *root = f.document->document;
    const os64_html_node_t *p3 = native_id((os64_html_node_t *)root, "p3");
    os64_dom_set_current_script(f.binding, p3);
    /* The runtime is spent after the limit, so what ran is told through
     * alert, which the fixture keeps. */
    const char *source = INSIDE_PRELUDE
        "const fr=document.createDocumentFragment();fr.append(S(`alert('k0');for(;;){}`,'k0'));"
        "for(let i=1;i<10;i++)fr.append(S(`alert('k${i}')`,'k'+i));"
        "try{document.body.append(fr)}catch(e){alert('caught')}alert('after');";
    os64_js_outcome_t out;
    dom_clock_step = 1000;
    os64_js_status_t status = os64_js_run(f.runtime, source, strlen(source), "inside-sticky.js", &out);
    dom_clock_step = 0;
    check(status == OS64_JS_LIMIT && out.limit == OS64_JS_LIMIT_EXECUTION,
          "inside sticky: the outer script ends with the inner script's limit, not another error");
    check(!strcmp(inside.alerted, "k0,"),
          "inside sticky: the verb's throw is not caught, the outer script goes no further and no later script runs");
    bool later_unmarked = true;
    char id[4];
    for (int i = 1; i < 10; i++) {
        snprintf(id, sizeof(id), "k%d", i);
        const os64_html_node_t *k = native_id((os64_html_node_t *)root, id);
        later_unmarked = later_unmarked && k != NULL && os64_dom_script_start(f.binding, k) == 1;
    }
    check(later_unmarked, "inside sticky: the scripts after it are connected and not marked");
    check(inside.ran == 1 && inside.told[0].node == native_id((os64_html_node_t *)root, "k0") &&
          (inside.told[0].status == OS64_JS_LIMIT || inside.told[0].status == OS64_JS_FAILED_RUNTIME),
          "inside sticky: the host is told the sticky status, for that script alone");
    check(f.binding->current_script == p3, "inside sticky: the outer's currentScript is back");
    os64_dom_set_current_script(f.binding, NULL);
    fixture_free(&f);
}

/* A host's cancel that lands after the engine last looked (inside the
 * alert below), so the inner script ends as if nothing happened and the
 * settings call reports the cancel with no exception pending. run_inside
 * throws one and makes it uncatchable: the outer script's catch and
 * finally do not run, nor anything after the verb. Settings only: without
 * them the inner run has no outcome to report, and the outer script stops
 * where the engine next looks. The outer's log is read straight from its
 * context, since the runtime refuses its doors after a sticky failure;
 * strings and += make no call that could stop it sooner. Each verb is one
 * that connects a script or fills one connected empty (`x`). */
static const char *const kInsideCancel[] = {
    "document.body.append(S(T,'x9'))", "x.append(T)", "x.textContent=T", "x.text=T", "x.innerHTML=T", "x.innerText=T",
    "x.setHTMLUnsafe(T)", "x.firstChild.splitText(0)", "x.append(document.createComment('c'))",
    "x.lastChild.outerHTML=''", "x.lastChild.outerHTML=T"
};

static void inside_cancel_case(const char *verb)
{
    DomFixture f = inside_fixture(true);
    if (!fixture_ready(&f)) return;
    bool holds = strstr(verb, "firstChild") != NULL || strstr(verb, "createComment") != NULL ||
                 strstr(verb, "lastChild") != NULL;
    inside.cancel = f.runtime;
    os64_js_outcome_t out;
    JSContext *ctx = os64_js_context(f.runtime, OS64_JS_ABI_ID, &out);
    char source[1024], label[160];
    snprintf(source, sizeof(source), INSIDE_PRELUDE
             "globalThis.log='';const T=\"alert('cancel');log+='inner;'\",x=S('','x9');document.body.append(x);"
             "if(%d){x.append('');%s}"
             "try{%s;log+='after verb;'}"
             "catch(e){log+='caught;'}finally{log+='finally;'}log+='after;'", holds,
             strstr(verb, "lastChild") != NULL ? "x.append(document.createElement('b'))" : "x.firstChild.data=T", verb);
    os64_js_status_t status = os64_js_run(f.runtime, source, strlen(source), "inside-cancel.js", &out);
    inside.cancel = NULL;
    if (!strcmp(verb, "x.lastChild.outerHTML=''")) {
        /* Nothing goes into the script: nothing is prepared. */
        check(status == OS64_JS_OK && inside.ran == 0, "inside cancel: a removal prepares nothing");
        fixture_free(&f);
        return;
    }
    snprintf(label, sizeof(label), "inside cancel: the outer script ends cancelled: %s", verb);
    check(status == OS64_JS_CANCELLED, label);
    char log[64] = "?";
    if (ctx != NULL) {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue value = JS_GetPropertyStr(ctx, global, "log");
        const char *text = JS_IsString(value) ? JS_ToCString(ctx, value) : NULL;
        if (text != NULL) snprintf(log, sizeof(log), "%s", text);
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, global);
    }
    snprintf(label, sizeof(label), "inside cancel: neither the catch, the finally nor any later outer statement runs: %s",
             verb);
    check(!strcmp(log, "inner;"), label);
    snprintf(label, sizeof(label), "inside cancel: the host is told the cancel, for the inner script: %s", verb);
    check(inside.ran == 1 && inside.told[0].status == OS64_JS_CANCELLED, label);
    fixture_free(&f);
}

static void inside_cancel_cases(void)
{
    for (size_t i = 0; i < sizeof(kInsideCancel) / sizeof(kInsideCancel[0]); i++) inside_cancel_case(kInsideCancel[i]);
}

/* The binding stops delivering inside the run (the inner script makes the
 * host depart it): its state is set back, the host is told nothing, and
 * the scripts after it are not marked. */
static void inside_departed_cases(bool settings)
{
    DomFixture f = inside_fixture(settings);
    if (!fixture_ready(&f)) return;
    const os64_html_node_t *root = f.document->document;
    inside.depart = f.binding;
    const char *source = INSIDE_PRELUDE
        "const fr=document.createDocumentFragment();fr.append(S(`alert('depart');globalThis.r0=1`,'s0'),"
        "S('globalThis.r1=1','s1'));document.body.append(fr);";
    os64_js_outcome_t out;
    (void)os64_js_run(f.runtime, source, strlen(source), "inside-departed.js", &out);
    check(inside.connected == 1 && inside.ran == 0, "inside departed: the host is told nothing after the run");
    /* The scripts' ids differ from the globals they set: an id is a
     * named property of the window, and would answer for `r1`. */
    check(inside_global(&f, "r0") == 1 && inside_global(&f, "r1") == -2 &&
          os64_dom_script_start(f.binding, native_id((os64_html_node_t *)root, "s1")) == 1,
          "inside departed: the script that departed finished; the next is neither marked nor run");
    check(f.binding->current_script == NULL, "inside departed: currentScript is set back");
    inside.depart = NULL;
    fixture_free(&f);
}

/* c13: a script runs in the realm of the document it is connected to,
 * whoever made it and whoever connected it. */
static void inside_realm_cases(bool settings)
{
    os64_js_config_t config = fixture_config();
    config.limits.memory_bytes = 64u * 1024 * 1024;
    os64_js_runtime_t *runtime = NULL;
    os64_js_outcome_t out;
    check(os64_js_create(&config, OS64_JS_ABI_ID, &runtime, &out) == OS64_JS_OK, "inside realms: runtime");
    if (runtime == NULL) return;
    os64_dom_cluster_limits_t limits = {64u<<20, 16u<<20, 8u<<20, 256u<<20, 128u<<20};
    os64_dom_cluster_t *cluster = settings ? os64_dom_cluster_create_with_browser_jobs(runtime, &limits, &out)
                                           : os64_dom_cluster_create(runtime, &limits, &out);
    check(cluster != NULL, "inside realms: cluster");
    if (cluster == NULL) { os64_js_destroy(runtime); return; }
    os64_js_realm_t *realms[2] = {os64_js_primary_realm(runtime, OS64_JS_ABI_ID, &out), NULL};
    check(os64_js_realm_create(runtime, OS64_JS_ABI_ID, &realms[1], &out) == OS64_JS_OK, "inside realms: second realm");
    memset(&inside, 0, sizeof(inside));
    bool made = realms[1] != NULL;
    for (size_t i = 0; i < 2 && made; ++i) {
        DomFixture f = fixture_configured(0, 0, &config);
        os64_js_destroy(f.runtime);
        os64_dom_options_t options = inside_options(i == 0 ? "https://a.test/" : "https://b.test/");
        os64_dom_admission_t result = os64_dom_create_in_realm(cluster, realms[i], f.document, f.state, &options, &out);
        if (!result.consumed) { os64_page_state_free(f.state); os64_html_document_free(f.document); }
        made = result.binding != NULL;
    }
    check(made, "inside realms: two members");
    if (made) {
        check(os64_js_realm_task_begin(realms[0], OS64_JS_ABI_ID, "inside exchange", &out) == OS64_JS_OK,
              "inside realms: exchange task");
        for (size_t i = 0; i < 2; ++i) {
            JSContext *ctx = os64_js_realm_context(realms[i], OS64_JS_ABI_ID, &out);
            JSValue global = JS_GetGlobalObject(ctx);
            for (size_t j = 0; j < 2; ++j) {
                JSContext *other = os64_js_realm_context(realms[j], OS64_JS_ABI_ID, &out);
                check(JS_SetPropertyStr(ctx, global, j == 0 ? "A" : "B", JS_GetGlobalObject(other)) >= 0,
                      "inside realms: trusted setup exchanges the globals");
            }
            JS_FreeValue(ctx, global);
        }
        check(os64_js_task_end(runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK, "inside realms: exchange ends");
        inside_realm_run(realms[0],
            "const s=B.document.createElement('script');s.text='globalThis.w1=\"B\"';B.document.body.append(s);"
            "assert(B.w1==='B'&&globalThis.w1===undefined,'B-made into B: runs in B');"
            "const t=S('globalThis.w2=\"B\"');B.document.body.append(t);"
            "assert(B.w2==='B'&&globalThis.w2===undefined,'A-made into B: runs in B');",
            "inside realms: a script runs in the realm of the document it is connected to");
        inside_realm_run(realms[1],
            "const u=S('globalThis.w3=\"A\"');A.document.body.append(u);"
            "assert(A.w3==='A'&&globalThis.w3===undefined,'B-made into A: runs in A');",
            "inside realms: and the other way");
        check(inside.ran == 3 && inside.told[0].status == OS64_JS_OK && inside.told[1].status == OS64_JS_OK &&
              inside.told[2].status == OS64_JS_OK, "inside realms: each run told to its owner's host, OK");
        /* A script of A's verb that an earlier one moved into B while it
         * was empty (connected there, it was neither marked nor run) and
         * then gave text while its type was no script's, so nothing ran
         * it: when A's verb reaches it, it runs in B, as B's
         * currentScript, and what it throws is B's error event. */
        inside_realm_run(realms[0],
            "globalThis.errs=[];B.errs=[];addEventListener('error',()=>errs.push('A'));"
            "B.addEventListener('error',e=>B.errs.push(B.document.currentScript.id+' '+e.message));"
            "const fr=document.createDocumentFragment();"
            "fr.append(S(`const e=document.getElementById('e13'),f=document.getElementById('f13');"
            "B.document.body.append(e,f);e.type=f.type='x/y';e.text='globalThis.w4=document.currentScript.id';"
            "f.text='throw new Error(\"f13\")';e.type=f.type=''`),S('','e13'),S('','f13'));"
            "document.body.append(fr);"
            "assert(B.w4==='e13'&&globalThis.w4===undefined,'moved empty into B, then given text: runs in B');"
            "assert(B.errs.length===1&&B.errs[0].indexOf('f13 ')===0&&B.errs[0].indexOf('f13',4)>0&&errs.length===0,"
            "'its throw is B\\'s error event: '+B.errs.join()+' / '+errs.join());",
            "inside realms: a script an earlier one moved runs in the realm it was moved to");
        check(inside.ran == 6 && inside.told[3].status == OS64_JS_OK && inside.told[4].status == OS64_JS_OK &&
              inside.told[5].status == OS64_JS_EXCEPTION && strstr(inside.told[5].message, "f13") != NULL,
              "inside realms: the moved scripts are told to the host after the one that moved them");
    }
    os64_dom_cluster_drain(cluster);
    os64_js_destroy(runtime);
    os64_dom_cluster_free(cluster);
    check(live == 0 && dom_live == 0 && !dom_allocations, "inside realms: everything freed");
}

static void dom_script_inside_cases(void)
{
    for (int settings = 0; settings < 2; settings++) {
        inside_verb_cases(settings);
        inside_sticky_cases(settings);
        inside_departed_cases(settings);
        inside_realm_cases(settings);
    }
    inside_cancel_cases();
}
