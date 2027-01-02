/* ES MODULES, END TO END (MODERN_WEB.md § Slice 3; modules.h): a page's
 * module scripts through yonder's window, their graphs fetched as a
 * script's requests are (the real fetch job against the fake libfetch,
 * landed by request_land), compiled as they land, and run in HTML's order.
 * Classic scripts' sources land by script_land, as they always have. */

#define MODULE_JS "Content-Type: text/javascript\r\n"

/* The text an element holds, "" for none. */
static const char *element_text(const char *id) {
    os64_html_node_t *n=probe_id(id);
    return n!=NULL && n->first_child!=NULL && n->first_child->kind==OS64_HTML_TEXT ? n->first_child->text : "";
}

/* A page whose scripts write what ran, in order, into #out. */
static void module_page(const char *rest) {
    char page[4096];
    snprintf(page,sizeof(page),"<p id=out></p><script>var order=[];function note(n){order.push(n);"
        "document.getElementById('out').textContent=order.join('|')}</script>%s",rest);
    loop_page(page);
}

/* A graph of three, fetched beside the parse: each module once, its
 * imports first, the page waiting for it as for a deferred script. */
static void module_graph_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/a.js",200,MODULE_JS,"import {b} from './b.js';import './c.js';note('a'+b);");
    fake_answer("GET","http://fixture.test/m/b.js",200,MODULE_JS,"import './c.js';export const b='B';note('b');");
    fake_answer("GET","http://fixture.test/m/c.js",200,MODULE_JS,"note('c');");
    module_page("<script type=module src=/m/a.js></script>");
    check(loop_settle() && nrequest_jobs==1 && g.page.tree==NULL,
          "modules: the entry is fetched, and the page waits for it as for a deferred script");
    check(request_land("/m/a.js") && nrequest_jobs==2,"modules: its imports are fetched as it lands");
    check(request_land("/m/b.js") && request_land("/m/c.js") && nrequest_jobs==0,
          "modules: c, imported twice, is fetched once");
    check(loop_settle() && g.page.tree!=NULL && script_rebuild() && probe_text_is("out","c|b|aB"),
          "modules: the graph runs once it is all in, each module once, its imports first");
    check(strstr(request_record_text(),"MISSING script module")==NULL,"modules: a module that ran is not missing");
    check(strstr(request_record_text(),"\nmodules compiled: 3 in 0 us, 108 bytes\n")!=NULL,
          "modules: the record says what the page's compiles cost, all of them on one line");
    request_drop();
}

/* HTML's order: a parser-inserted module is deferred, among the defer
 * scripts in document order; an async one runs when its graph is ready; a
 * nomodule classic script does not run where modules do. */
static void module_order_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/async.js",200,MODULE_JS,"note('async module')");
    module_page("<script>document.addEventListener('DOMContentLoaded',()=>note('DOMContentLoaded'))</script>"
        "<script type=module>note('inline module')</script><script defer src=/d.js></script>"
        "<script type=module async src=/m/async.js></script><script nomodule>note('nomodule')</script>"
        "<script>note('inline classic')</script>");
    /* The page arrives only once its deferred scripts have run, so what
     * ran is read at the end; the order it was written in is the proof. */
    check(loop_settle() && g.page.tree==NULL,"modules: after the parse the page waits for its defer script");
    check(request_land("/m/async.js") && loop_settle() && g.page.tree==NULL,
          "modules: the async module lands, and the page still waits");
    check(script_land("/d.js","note('defer')") && loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          probe_text_is("out","inline classic|inline module|async module|defer|DOMContentLoaded"),
          "modules: the inline module first of the deferred, the async one as it landed, the defer script, "
          "then DOMContentLoaded; the nomodule script never");
    request_drop();
}

/* import.meta.url is the page's for an inline module; a dynamic import()
 * is fetched on the window thread inside its task; a module a script
 * connects runs when its graph is ready, compiled between tasks. */
static void module_dynamic_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/dyn.js",200,MODULE_JS,"export default 'dyn';");
    module_page("<script type=module>note(import.meta.url);import('/m/dyn.js').then(m=>note(m.default))</script>"
        "<script>var s=document.createElement('script');s.type='module';"
        "s.textContent=\"note('connected ' + (this === undefined ? 'module' : 'classic'))\";"
        "document.body.appendChild(s)</script>");
    check(loop_load() && g.page.tree!=NULL && script_rebuild(),"modules: the page with a dynamic import arrives");
    const char *out=element_text("out");
    /* A module's `this` is undefined, a classic script's the window: the
     * connected script ran as the module its `type` property made it. */
    check(strstr(out,"http://fixture.test/final")!=NULL && strstr(out,"dyn")!=NULL &&
          strstr(out,"connected module")!=NULL,
          "modules: import.meta.url, the dynamic import's default, and the connected module, run as one");
    check(strstr(request_record_text(),"request GET http://fixture.test/m/dyn.js: 200")!=NULL &&
          strstr(request_record_text(),"synchronous")!=NULL,
          "modules: the record says the dynamic import stopped the page to fetch");
    request_drop();
}

/* A classic script's dynamic import(), as a bundler's lazy chunk is loaded:
 * it resolves against the script's own address, not the page's. */
static void module_classic_import_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/s/chunk.js",200,MODULE_JS,"export default 'chunk';");
    module_page("<script src=/s/loader.js></script>");
    check(loop_settle() && script_land("/s/loader.js","import('./chunk.js').then(m=>note(m.default))") &&
          loop_settle() && g.page.tree!=NULL && script_rebuild() && probe_text_is("out","chunk"),
          "modules: a classic script's import() resolves against the script's address");
    request_drop();
}

/* Each way a module fails: its line is on the record; one that could not
 * be fetched or is not JavaScript runs nothing, and a syntax error, an
 * import naming no module and a throw each fire the window's error (HTML's
 * error to rethrow). */
static void module_failure_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/a.js",200,MODULE_JS,"import './missing.js';note('never')");
    fake_answer("GET","http://fixture.test/m/missing.js",404,"","");
    fake_answer("GET","http://fixture.test/m/plain.js",200,"Content-Type: text/plain\r\n","note('plain')");
    fake_answer("GET","http://fixture.test/m/bad.js",200,MODULE_JS,"note(;");
    module_page("<script>addEventListener('error',e=>note(e.message))</script>"
        "<script type=module src=/m/a.js></script><script type=module src=/m/plain.js></script>"
        "<script type=module src=/m/bad.js></script><script type=module>import 'lodash';note('bare')</script>"
        "<script type=module>throw Error('boom')</script>");
    check(loop_settle() && request_land("/m/a.js") && request_land("/m/plain.js") && request_land("/m/bad.js") &&
          request_land("/m/missing.js") && loop_settle() && g.page.tree!=NULL && script_rebuild(),
          "modules: a page of failing modules arrives");
    /* In the defer order: the two that could not be fetched or were not
     * JavaScript run nothing; the syntax error, the bare import and the
     * throw each reach the window as a script's error. */
    check(probe_text_is("out","Uncaught SyntaxError: unexpected token in expression: ';'|"
                              "Uncaught TypeError: cannot resolve module specifier 'lodash'|Uncaught Error: boom"),
          "modules: none ran; a syntax error, a bare import and a throw each fired the window's error");
    const char *record=request_record_text();
    check(strstr(record,"FAILED script http://fixture.test/m/missing.js: the module's server did not answer it")!=NULL &&
          strstr(record,"FAILED script http://fixture.test/m/plain.js: the module is not typed as JavaScript")!=NULL &&
          strstr(record,"FAILED script http://fixture.test/m/bad.js: SyntaxError")!=NULL &&
          strstr(record,"names no module")!=NULL,
          "modules: each failure is on the record by its module's address");
    request_drop();
}

static int count_in(const char *text, const char *needle);

/* MODULE_FAILURES.md: a module whose evaluation rejects after a top-level
 * await is reported as a script's failure, once, on the record (and the
 * window's error event hears it once), however it was loaded. A module
 * that throws at once is reported as before, and only once. */
static void module_late_failure_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/late.js",200,MODULE_JS,"await 0; throw Error('late src')");
    module_page("<script>addEventListener('error',e=>note(e.message))</script>"
        "<script type=module src=/m/late.js></script>"
        "<script type=module>await 0; throw Error('late inline')</script>"
        "<script>var s=document.createElement('script');s.type='module';"
        "s.textContent=\"await 0; throw Error('late inserted')\";document.head.appendChild(s)</script>"
        "<script type=module>throw Error('at once')</script>");
    check(loop_settle() && request_land("/m/late.js") && loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          loop_settle(),"modules: a page of late-failing modules arrives");
    const char *out=element_text("out");
    const char *record=request_record_text();
    check(count_in(out,"Uncaught Error: late src")==1 && count_in(out,"Uncaught Error: late inline")==1 &&
          count_in(out,"Uncaught Error: late inserted")==1 && count_in(out,"Uncaught Error: at once")==1,
          "modules: the window's error event hears each failure once, late or at once");
    check(count_in(record,"FAILED script http://fixture.test/m/late.js: late src")==1 &&
          count_in(record,": late inline")==1 && count_in(record,": late inserted")==1 &&
          count_in(record,": at once")==1 && strstr(record,"unhandled rejection")==NULL,
          "modules: each is a FAILED line on the record, once, a late one as surely as one at once");
    request_drop();
}

/* A module's body goes on after a top-level `await`, as an async
 * function's does after its own, whether a classic script or the module
 * called it. */
static void module_top_level_await_case(void) {
    fake_fetch_reset();
    module_page("<script>async function f(){await 0;note('classic')}f()</script>"
        "<script type=module>async function g(){await 0;note('g')}g();"
        "note('a');try{await 0;note('b')}catch(e){note('caught')}</script>");
    check(loop_settle() && g.page.tree!=NULL && script_rebuild() && loop_settle(),
          "modules: a page with a top-level await arrives");
    const char *record=request_record_text();
    check(probe_text_is("out","classic|a|g|b") && strstr(record,"\nFAILED ")==NULL,
          "modules: async functions and a module's body each go on after an await");
    request_drop();
}

/* A rejection awaited at a module's top level is thrown inside its body,
 * where its own `catch` takes it, and the body goes on after it. */
static void module_await_catch_case(void) {
    fake_fetch_reset();
    module_page("<script type=module>try{await Promise.reject(Error('r'));note('no')}"
        "catch(e){note('caught '+e.message)}await 0;note('end')</script>");
    check(loop_settle() && g.page.tree!=NULL && script_rebuild() && loop_settle() &&
          probe_text_is("out","caught r|end") && strstr(request_record_text(),"\nFAILED ")==NULL,
          "modules: a top-level await's rejection reaches the body's own catch, and the body goes on");
    request_drop();
}

/* A module that awaits twice and then throws runs every part of its body,
 * and its throw is its own failure: the error event hears it once and the
 * record names it once, never as an unhandled rejection. */
static void module_await_throw_case(void) {
    fake_fetch_reset();
    module_page("<script>addEventListener('error',e=>note('err '+e.message))</script>"
        "<script type=module>note('a');await 0;note('b');await 0;note('c');throw Error('late')</script>");
    check(loop_settle() && g.page.tree!=NULL && script_rebuild() && loop_settle(),
          "modules: a page whose module throws after two awaits arrives");
    const char *record=request_record_text();
    check(probe_text_is("out","a|b|c|err Uncaught Error: late") &&
          count_in(record,"FAILED script http://fixture.test/final#inline-3: late, at ")==1 &&
          strstr(record,"unhandled rejection")==NULL,
          "modules: a module runs to its throw after two awaits, and the throw is its own failure, once");
    request_drop();
}

/* A static import whose module awaits at its top level: the importer runs
 * when it has finished, and goes on after an await of its own. */
static void module_await_import_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/x.js",200,MODULE_JS,"note(1);await 0;note(2);export default 7");
    module_page("<script type=module>import x from '/m/x.js';note('x'+x);await 0;note('after')</script>");
    check(loop_settle() && request_land("/m/x.js") && loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          loop_settle() && probe_text_is("out","1|2|x7|after") && strstr(request_record_text(),"\nFAILED ")==NULL,
          "modules: an import that awaits finishes first, and its importer goes on after its own await");
    request_drop();
}

/* A navigation asked for after a top-level await is the page's own, from
 * its origin, as one asked for by a classic script is (loop_navigates). */
static void module_await_navigation_case(void) {
    fake_fetch_reset();
    module_page("<script type=module>await 0;location.href='/next'</script>");
    loop_settle();
    check(g.stream.active && pool_work.job!=NULL &&
          os64_streq(((yonder_trip_t *)pool_work.job)->url,"http://fixture.test/next"),
          "modules: a navigation asked for after a top-level await starts, to the address resolved against the page");
    if(pool_work.job!=NULL) {
        const yonder_trip_t *t=pool_work.job;
        check(t->metadata.site==WAY_SITE_SAME_ORIGIN && !t->metadata.activation &&
              os64_streq(t->metadata.origin.host,"fixture.test"),
              "modules: a navigation after a top-level await is the page's, from its origin, and nobody's");
    }
    loop_drop();
}

/* A message posted after a top-level await comes from the page's own
 * window, with the page's origin: HTML takes both from the incumbent
 * settings, which after the await are the module's own. */
static void module_await_message_case(void) {
    fake_fetch_reset();
    module_page("<script>addEventListener('message',e=>note(e.origin+' '+(e.source===window)))</script>"
        "<script type=module>await 0;postMessage('x','*')</script>");
    check(loop_settle() && g.page.tree!=NULL && script_rebuild() && loop_settle(),
          "modules: a page that posts a message after a top-level await arrives");
    for(int i=0;i<4;i++) script_turn();
    check(probe_text_is("out","http://fixture.test true") &&
          strstr(request_record_text(),"\nFAILED ")==NULL,
          "modules: a message posted after a top-level await comes from the page's window, with its origin");
    request_drop();
}

/* Each case above holds one expectation in all three modes: frames off,
 * frames on, and frames off with the browser-job policy forced on, which
 * this runs again with the policy on, and says which mode failed. */
static void module_await_cases_forced(void (*const cases[])(void), size_t count) {
    for(size_t i=0;i<count;i++) cases[i]();
    if(s_frames_switch) return;
    unsigned before=failures;
    fixture_browser_jobs=true;
    for(size_t i=0;i<count;i++) cases[i]();
    fixture_browser_jobs=false;
    check(failures==before,"modules: the top-level await cases hold with the browser-job policy forced on");
}

/* How often `needle` is in `text`. */
static int count_in(const char *text, const char *needle) {
    int n=0;
    for(const char *at=strstr(text,needle);at!=NULL;at=strstr(at+1,needle)) n++;
    return n;
}

/* A Vite page: its entry first, then the preloads of what it imports. A
 * preload begins its module's fetch before the entry lands, and the entry's
 * import finds it fetched, once; a preload nothing imports is fetched and
 * never run, and one whose `as` is a style's is not a module's. The entry's
 * first question is Vite's: whether the browser preloads modules itself. */
static void module_preload_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/main.js",200,MODULE_JS,
        "import {v} from './vendor.js';const r=document.createElement('link').relList;"
        "note(r.supports('modulepreload')?'native':'polyfill');note(v);");
    fake_answer("GET","http://fixture.test/m/vendor.js",200,MODULE_JS,"export const v='V';note('vendor');");
    fake_answer("GET","http://fixture.test/m/extra.js",200,MODULE_JS,"note('extra');");
    module_page("<script type=module src=/m/main.js></script><link rel=modulepreload href=/m/vendor.js>"
        "<link rel='MODULEPRELOAD other' href=/m/extra.js><link rel=modulepreload as=style href=/m/look.js>");
    check(loop_settle() && nrequest_jobs==3,"modules: the entry and two preloads are fetched beside the parse");
    check(request_land("/m/main.js") && nrequest_jobs==2,"modules: the entry's import is the preload already out");
    check(request_land("/m/vendor.js") && request_land("/m/extra.js") && loop_settle() && g.page.tree!=NULL &&
          script_rebuild() && probe_text_is("out","vendor|native|V"),
          "modules: the graph runs with the preloaded module, and the unimported preload runs nothing");
    const char *record=request_record_text();
    check(count_in(record,"request GET http://fixture.test/m/vendor.js")==1 && strstr(record,"/m/look.js")==NULL,
          "modules: the preloaded module was fetched once, and the style one never");
    request_drop();
}

/* A classic script's import() of a module a deferred graph is still
 * fetching takes the fetch over, inline, and its answer never comes: the
 * graph is walked again between tasks, so the deferred module runs and the
 * page arrives, rather than waiting for an answer nobody will give. */
static void module_takeover_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/main.js",200,MODULE_JS,"import {u} from './util.js';note('main '+u);");
    fake_answer("GET","http://fixture.test/m/util.js",200,MODULE_JS,"export const u='U';note('util');");
    module_page("<script type=module src=/m/main.js></script><script src=/s/late.js></script>");
    check(loop_settle() && request_land("/m/main.js") && nrequest_jobs==1,
          "modules: the deferred entry lands, its import is out, the classic script waits");
    check(script_land("/s/late.js","import('/m/util.js').then(m=>note('dyn '+m.u))") && loop_settle() &&
          g.page.tree!=NULL && script_rebuild() && probe_text_is("out","util|dyn U|main U"),
          "modules: the import() took the fetch over, and the deferred graph still ran");
    request_drop();
}

/* A module answered 204 (no body) is an empty module: its importer runs. */
static void module_no_content_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/main.js",200,MODULE_JS,"import './empty.js';note('after empty');");
    fake_answer("GET","http://fixture.test/m/empty.js",204,MODULE_JS,"");
    module_page("<script type=module src=/m/main.js></script>");
    check(loop_settle() && request_land("/m/main.js") && request_land("/m/empty.js") && loop_settle() &&
          g.page.tree!=NULL && script_rebuild() && probe_text_is("out","after empty"),
          "modules: a 204 module is an empty one, and its importer runs");
    request_drop();
}

/* With the Modern Web surface off, a module is what the page asked for and
 * did not get, and nothing of it runs; an import map is too. */
static void module_modern_off_case(void) {
    fake_fetch_reset();
    loop_modern_off=true;
    module_page("<script type=importmap>{\"imports\":{\"a\":\"/a.js\"}}</script><script type=module>note('module')</script>");
    check(loop_settle() && g.page.tree!=NULL && script_rebuild() && element_text("out")[0]=='\0',
          "modules: with modern off a module does not run");
    check(strstr(request_record_text(),"MISSING script module (1)")!=NULL &&
          strstr(request_record_text(),"MISSING script importmap (1)")!=NULL,
          "modules: and it and the import map are on the record as missing");
    loop_modern_off=false;
    request_drop();
}

/* IMPORT MAPS (MODERN_WEB.md § Import maps, as built): a parser-inserted map
 * registers before the parse goes on, so the modules after it import bare
 * names through it: an exact rule, a prefix rule, and a scope over the
 * modules beneath a path, each fetched once at the address it maps to. */
static void import_map_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/lib/react.js",200,MODULE_JS,"export default 'react 19';");
    fake_answer("GET","http://fixture.test/lib/react-17.js",200,MODULE_JS,"export default 'react 17';");
    fake_answer("GET","http://fixture.test/lib/util/fmt.js",200,MODULE_JS,"export const fmt=s=>'<'+s+'>';");
    fake_answer("GET","http://fixture.test/m/legacy/old.js",200,MODULE_JS,"import r from 'react';note('old '+r);");
    module_page("<script type=importmap>{\"imports\":{\"react\":\"/lib/react.js\",\"util/\":\"/lib/util/\"},"
        "\"scopes\":{\"/m/legacy/\":{\"react\":\"/lib/react-17.js\"}}}</script>"
        "<script type=module>import r from 'react';import {fmt} from 'util/fmt.js';note(fmt(r));"
        "note(HTMLScriptElement.supports('importmap'))</script>"
        "<script type=module src=/m/legacy/old.js></script>");
    check(loop_settle() && request_land("/lib/react.js") && request_land("/lib/util/fmt.js") &&
          request_land("/m/legacy/old.js") && request_land("/lib/react-17.js") && loop_settle() &&
          g.page.tree!=NULL && script_rebuild() && probe_text_is("out","<react 19>|true|old react 17"),
          "importmap: a bare name, a prefix and a scope each import what the map says");
    const char *record=request_record_text();
    check(count_in(record,"request GET http://fixture.test/lib/react.js")==1 && strstr(record,"names no module")==NULL &&
          strstr(record,"bare name")==NULL && strstr(record,"MISSING script importmap")==NULL,
          "importmap: each module was fetched once, and nothing is missing or failed");
    request_drop();
}

/* A map that does not parse fires the window's error and registers
 * nothing, so a bare import after it throws; one with `src` is never
 * fetched; a bare name no map maps is on the record as such. */
static void import_map_failure_case(void) {
    fake_fetch_reset();
    module_page("<script>addEventListener('error',e=>note(e.error&&e.error.name))</script>"
        "<script type=importmap>{imports:{}}</script><script type=importmap src=/map.json></script>"
        "<script type=importmap>[]</script><script type=importmap>{\"imports\":{\"a\":\"/a.js\"}}</script>"
        "<script type=module>import 'lodash';note('never')</script>");
    check(loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          probe_text_is("out","SyntaxError|TypeError|TypeError"),
          "importmap: a syntax error and a top-level array each fire the window's error, and the bare import throws");
    const char *record=request_record_text();
    check(strstr(record,"an import map is never fetched")!=NULL && strstr(record,"/map.json")==NULL &&
          strstr(record,"is a bare name no import map maps")!=NULL,
          "importmap: src is not fetched, and the bare name is on the record as one no map maps");
    request_drop();
}

/* Two maps merge, the first's rule winning where both name a key; a map a
 * script connects registers before the next task; and a rule for a name
 * already resolved is dropped, so a name means one thing for the page's
 * life. */
static void import_map_merge_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/a1.js",200,MODULE_JS,"export default 'a1';");
    fake_answer("GET","http://fixture.test/m/b.js",200,MODULE_JS,"export default 'b';");
    fake_answer("GET","http://fixture.test/m/c.js",200,MODULE_JS,"export default 'c';");
    module_page("<script type=importmap>{\"imports\":{\"a\":\"/m/a1.js\"}}</script>"
        "<script type=importmap>{\"imports\":{\"a\":\"/m/a2.js\",\"b\":\"/m/b.js\"}}</script>"
        "<script>var s=document.createElement('script');s.type='importmap';"
        "s.textContent='{\"imports\":{\"c\":\"/m/c.js\",\"b\":\"/m/b2.js\"}}';document.head.appendChild(s)</script>"
        "<script type=module>import a from 'a';import b from 'b';import c from 'c';note(a+b+c)</script>");
    check(loop_settle() && request_land("/m/a1.js") && request_land("/m/b.js") && request_land("/m/c.js") &&
          loop_settle() && g.page.tree!=NULL && script_rebuild() && probe_text_is("out","a1bc"),
          "importmap: the first map's a and b stand, the connected map's c joins them");
    request_drop();
}

/* An import map that is the page's first script is marked started as it
 * registers, as every script is: a script that takes it out, rewrites it
 * and puts it back registers nothing more. */
static void import_map_started_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/a.js",200,MODULE_JS,"export default 'a';");
    loop_page("<script type=importmap id=map>{\"imports\":{\"a\":\"/m/a.js\"}}</script><p id=out></p>"
        "<script>var order=[];function note(n){order.push(n);document.getElementById('out').textContent=order.join('|')}"
        "var m=document.getElementById('map');m.remove();m.textContent='{\"imports\":{\"b\":\"/m/b.js\"}}';"
        "document.head.appendChild(m)</script>"
        "<script type=module>import a from 'a';note(a);import('b').then(()=>note('b mapped'),e=>note(e.name))</script>");
    check(loop_settle() && request_land("/m/a.js") && loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          probe_text_is("out","a|TypeError"),
          "importmap: the first script's map is started, and moved and rewritten it registers nothing");
    request_drop();
}

/* An import map's addresses resolve against the document's base URL when
 * it was prepared, as an inline module's imports do; and that base URL is
 * the inline module's import.meta.url, whatever <base> becomes after. */
static void import_map_base_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/base/lib.js",200,MODULE_JS,"export default 'based';");
    module_page("<base href=/base/><script type=importmap>{\"imports\":{\"lib\":\"./lib.js\"}}</script>"
        "<script type=module>import l from 'lib';note(l+' '+import.meta.url)</script>"
        "<script>document.querySelector('base').href='/elsewhere/'</script>");
    check(loop_settle() && request_land("/base/lib.js") && loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          probe_text_is("out","based http://fixture.test/base/"),
          "importmap: its addresses resolve against the page's <base>, which is the inline module's meta URL");
    request_drop();
}

#ifndef YONDER_HOST_FAKES_ONLY    /* frames_js is this suite's own */
/* import.meta.resolve: what each specifier means in the page's own module,
 * in /sub/m.js and in a blob's or a data: module, through the page's import
 * map as an import's own; and the words of each refusal under yonder's
 * agent (`says` NULL: the one wording) and under Chrome's, Chrome 159's. */
#define RELATIVE_WORDS ": Relative references must start with either \"/\", \"./\", or \"../\"."
#define BASE_WORDS ": Invalid relative url or base scheme isn't hierarchical."
static const struct { const char *of, *specifier, *url, *says; } kMeta[] = {
    {"page", "./x", "http://fixture.test/x", NULL},
    {"page", "https://a.test/one.css", "https://a.test/one-9f.css", NULL},
    {"page", "HTTPS://A.TEST:443/one.css", "https://a.test/one-9f.css", NULL},
    {"page", "https://a.test/one.css?q", "https://a.test/one.css?q", NULL},
    {"page", "https://a.test/dir/f.css", "https://a.test/other/f.css", NULL},
    {"page", "/x.js", "http://fixture.test/x-9f.js", NULL},
    {"page", "bare", "http://fixture.test/mapped/bare.js", NULL},
    {"page", "pre/f.js", "http://fixture.test/mapped/pre/f.js", NULL},
    {"page", "mailto:a", "mailto:a", NULL},
    {"page", "unmapped", NULL, RELATIVE_WORDS},
    {"page", "insub", NULL, RELATIVE_WORDS},
    {"page", ".tomato", NULL, RELATIVE_WORDS},
    {"page", "?q", NULL, RELATIVE_WORDS},
    {"page", "https://", NULL, RELATIVE_WORDS},
    {"page", "", NULL, BASE_WORDS},
    {"page", "blocked", NULL, ": Import Map: \"blocked\" matches with \"blocked\" but is blocked by a null value"},
    {"page", "blocked/x", NULL, ": Import Map: \"blocked/x\" matches with \"blocked/\" but is blocked by a null value"},
    {"page", "up/../../../out", NULL,
     ": Import Map: \"up/../../../out\" matches with \"up/\" but is blocked due to backtracking"},
    {"sub", "./x", "http://fixture.test/sub/x", NULL},
    {"sub", "bare", "http://fixture.test/scoped/bare.js", NULL},
    {"sub", "insub", "http://fixture.test/scoped/insub.js", NULL},
    {"sub", "pre/f.js", "http://fixture.test/mapped/pre/f.js", NULL},
    {"data", "bare", "http://fixture.test/mapped/bare.js", NULL},
    {"data", "https://a.test/one.css", "https://a.test/one-9f.css", NULL},
    {"data", "./x", NULL, BASE_WORDS},
    {"data", "../x", NULL, BASE_WORDS},
    {"data", "/x", NULL, BASE_WORDS},
    {"data", "unmapped", NULL, RELATIVE_WORDS},
};
// What surrounds a specifier and what is inside one: a NUL (written ~ here,
// and in what is said) is a control like the others to a URL's parse, gone
// from either end and `%00` inside, and a character of a name that is no URL.
// A refusal's words show it as U+FFFD.
static const struct { const char *specifier, *url; } kMetaEnds[] = {
    {"./x~", "http://fixture.test/x"},          {"./a~x", "http://fixture.test/a%00x"},
    {"./x ~\\n~", "http://fixture.test/x"},     {"~./x", NULL},
    {"/a/x~", "http://fixture.test/a/x"},       {"~/a/x", NULL},
    {"~https://b.test/x", "https://b.test/x"},  {"https://b.test/x~", "https://b.test/x"},
    {" ~\\thttps://b.test/a~x~ ", "https://b.test/a%00x"},
    {"~https://a.test/one.css~", "https://a.test/one-9f.css"},
    {"~mailto:a~", "mailto:a"},                 {"mailto:~a", "mailto:%00a"},
    {"pre/~f.js", "http://fixture.test/mapped/pre/f.js"},
    {"bare~", NULL}, {"~bare", NULL}, {"ba~re", NULL}, {"unmapped~", NULL}, {"~", NULL}, {"ht~tps://b.test/x", NULL},
    {"./x ", "http://fixture.test/x"},          {"./x\\t", "http://fixture.test/x"},
    {"./x\\n", "http://fixture.test/x"},        {"./a x", "http://fixture.test/a%20x"},
    {"./a\\tx", "http://fixture.test/ax"},      {"./a\\nx", "http://fixture.test/ax"},
    {"./a\\x01x\\x01", "http://fixture.test/a%01x"},
    {" ./x", NULL}, {"\\t./x", NULL}, {"\\n/x", NULL}, {" bare", NULL}, {"bare ", NULL},
    {" https://b.test/x\\n", "https://b.test/x"}, {"\\n\\thttps://a.test/one.css", "https://a.test/one-9f.css"},
};
static void module_meta_ends_rows(void) {
    for (size_t i=0;i<sizeof(kMetaEnds)/sizeof(kMetaEnds[0]);i++) {
        char script[512],what[256];
        snprintf(script,sizeof(script),"{const s='%s'.replaceAll('~','\\0');let w;try{w=metas.page.resolve(s)}"
                 "catch(e){w=e instanceof TypeError&&e.message===\"cannot resolve module specifier '\"+s.replaceAll('\\0','\\ufffd')+\"'\"?'refused':e.message}"
                 "document.getElementById('out').textContent=w.replaceAll('\\0','~')}",kMetaEnds[i].specifier);
        snprintf(what,sizeof(what),"import.meta.resolve: what is around and inside '%s'",kMetaEnds[i].specifier);
        bool is=frames_js(script) && probe_text_is("out",kMetaEnds[i].url!=NULL ? kMetaEnds[i].url : "refused");
        check(is,what);
        if (!is) fprintf(stderr,"said %s\n",element_text("out"));
    }
}
static void module_meta_resolve_rows(bool chrome) {
    for (size_t i=0;i<sizeof(kMeta)/sizeof(kMeta[0]);i++) {
        char script[512],want[512],what[256];
        snprintf(script,sizeof(script),"try{said=metas.%s.resolve('%s')}catch(e){said=(e instanceof TypeError)+' '+e.message};"
                 "document.getElementById('out').textContent=said",kMeta[i].of,kMeta[i].specifier);
        if (kMeta[i].url!=NULL) snprintf(want,sizeof(want),"%s",kMeta[i].url);
        else if (chrome) snprintf(want,sizeof(want),"true Failed to resolve module specifier %s%s",kMeta[i].specifier,kMeta[i].says);
        else snprintf(want,sizeof(want),"true cannot resolve module specifier '%s'",kMeta[i].specifier);
        snprintf(what,sizeof(what),"import.meta.resolve: '%s' in the %s module, %s",kMeta[i].specifier,kMeta[i].of,
                 chrome ? "Chrome's agent" : "yonder's");
        bool is=frames_js(script) && probe_text_is("out",want);
        check(is,what);
        if (!is) fprintf(stderr,"said %s\nwant %s\n",element_text("out"),want);
    }
}
static void module_meta_resolve_case(void) {
    const char *chrome=NULL, *was=g.way.agent;
    for (size_t i=0;i<yonder_agent_npresets() && chrome==NULL;i++)
        if (way_chrome_major(yonder_agent_preset(i)->agent)!=0) chrome=yonder_agent_preset(i)->agent;
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/sub/m.js",200,MODULE_JS,"export const meta=import.meta;");
    module_page("<script type=importmap>{\"imports\":{\"bare\":\"/mapped/bare.js\",\"pre/\":\"/mapped/pre/\","
        "\"blocked\":null,\"blocked/\":\"/nothing\",\"up/\":\"/a/b/\",\"/x.js\":\"/x-9f.js\","
        "\"https://a.test/one.css\":\"https://a.test/one-9f.css\",\"https://a.test/dir/\":\"https://a.test/other/\"},"
        "\"scopes\":{\"/sub/\":{\"bare\":\"/scoped/bare.js\",\"insub\":\"/scoped/insub.js\"}}}</script>"
        "<script type=module>import {meta as sub} from '/sub/m.js';window.metas={page:import.meta,sub};"
        "import('data:text/javascript,export const meta=import.meta').then(m=>{metas.data=m.meta;note('in')})</script>");
    check(loop_settle() && request_land("/sub/m.js") && loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          probe_text_is("out","in"),"import.meta.resolve: three modules hand out their import.meta");
    module_meta_resolve_rows(false);
    module_meta_ends_rows();
    agent_use(chrome);
    module_meta_resolve_rows(true);
    request_drop();
    g.way.agent=was; g.way.identity=yonder_agent_identity(was);

    /* An import's specifier is read by the same rule: a space, a tab and a
     * newline go from the end of a relative one and from either end of an
     * absolute one, and before a relative one make it a bare name. */
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/ends.js",200,MODULE_JS,"export const url=import.meta.url;");
    module_page("<script type=module>import {url} from '/ends.js\\t\\n ';note(url);"
        "import(' \\n\\thttp://fixture.test/ends.js ').then(m=>{note(m.url);return import(' ./ends.js')})"
        ".catch(e=>note(e instanceof TypeError))</script>");
    check(loop_settle() && request_land("/ends.js") && loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          probe_text_is("out","http://fixture.test/ends.js|http://fixture.test/ends.js|true"),
          "an import's specifier: what is around an address goes, and makes a relative one a bare name");
    request_drop();

    /* The base is the document's when the module was made, a <base> moved
     * later or not, and a map a later script adds is asked too, save for
     * what was resolved before it (HTML's resolved module set). What an
     * import.meta lacks is the census's, read or asked. */
    fake_fetch_reset();
    module_page("<base href=/base/><script type=module>"
        "window.r=import.meta.resolve;document.querySelector('base').href='/elsewhere/';note(r('./x'));"
        "note(r('https://a.test/before.js'));"
        "note([import.meta.zzRead,'zzAsked' in import.meta,'resolve' in import.meta,Object.keys(import.meta)]);"
        "let s=document.createElement('script');s.type='importmap';s.textContent="
        "'{\"imports\":{\"https://a.test/before.js\":\"/late.js\",\"https://a.test/after.js\":\"/after.js\",\"b\":\"/b.js\"}}';"
        "document.head.append(s)</script>");
    check(loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          probe_text_is("out","http://fixture.test/base/x|https://a.test/before.js|,false,true,url,resolve"),
          "import.meta.resolve: the base is the one the module was made with");
    check(frames_js("order=[];note([r('https://a.test/before.js'),r('https://a.test/after.js'),r('b')])") &&
          probe_text_is("out","https://a.test/before.js,http://fixture.test/after.js,http://fixture.test/b.js"),
          "import.meta.resolve: a map added later is asked, save for what was resolved before it");
    const char *record=request_record_text();
    check(strstr(record,"\nMISSING member import.meta.zzRead (1)\n")!=NULL &&
          strstr(record,"\nMISSING asked-member import.meta.zzAsked (1)\n")!=NULL &&
          strstr(record,"import.meta.resolve")==NULL,
          "diag: what a page reads or asks of import.meta and it lacks is a line, and what it has is none");
    request_drop();
}
#undef RELATIVE_WORDS
#undef BASE_WORDS
#endif

/* Where a module failed (scripts.c's yonder_scripts_failure): a module is
 * compiled under its address, so a place in its own source is the line
 * and column alone, whether it threw or did not compile. */
static void module_place_case(void) {
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/throws.js",200,MODULE_JS,"note('throws');\n  null.x");
    fake_answer("GET","http://fixture.test/m/broken.js",200,MODULE_JS,"note('broken');\nlet = ;");
    module_page("<script type=module src=/m/throws.js></script><script type=module src=/m/broken.js></script>");
    check(loop_settle() && request_land("/m/throws.js") && request_land("/m/broken.js") && loop_settle(),
          "modules: a page whose modules throw and do not compile settles");
    const char *record=request_record_text();
    check(strstr(record,"FAILED script http://fixture.test/m/throws.js: cannot read property 'x' of null, "
                        "at 2:7 (1)")!=NULL,
          "modules: a module's own failure is at its line and column");
    check(strstr(record,"FAILED script http://fixture.test/m/broken.js: SyntaxError: variable name expected, "
                        "at 2:5 (2)")!=NULL,
          "modules: and one that does not compile, at its line, said when it compiled as its entry's rethrow says "
          "it: one line");
    request_drop();
}

/* A module nested past the parser's stack: a RangeError at the window with
 * no place in the source, as in Chrome 159. */
static void module_overflow_case(void) {
    enum { DEPTH = 50000 };
    static char deep[2*DEPTH+40];
    size_t at=(size_t)snprintf(deep,sizeof(deep),"export default ");
    memset(deep+at,'(',DEPTH); deep[at+DEPTH]='1'; memset(deep+at+DEPTH+1,')',DEPTH); deep[at+2*DEPTH+1]='\0';
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/deep.js",200,MODULE_JS,deep);
    module_page("<script>addEventListener('error',e=>note([e.message,e.error instanceof RangeError,e.lineno,"
        "e.colno].join(' ')))</script><script type=module src=/m/deep.js></script>");
    check(loop_settle() && request_land("/m/deep.js") && loop_settle() && g.page.tree!=NULL && script_rebuild() &&
          probe_text_is("out","Uncaught RangeError: stack overflow true 0 0"),
          "modules: one nested past the parser's stack is a RangeError with no place in it");
    check(strstr(request_record_text(),"FAILED script http://fixture.test/m/deep.js: RangeError: stack overflow (2)")
          !=NULL,"modules: said when it compiled as its entry's rethrow says it: one line");
    request_drop();
}

/* A data: module carries its source in its address, so it may be longer
 * than any other address yonder resolves: imported statically, imported
 * dynamically, as a module script's src, and as one that does not compile,
 * whose entry's rethrow imports it by its whole name (its error follows a
 * comment longer than the rethrow's old buffer). Each is decoded by the
 * real fetch job, from no network. */
static void module_data_case(void) {
    fake_fetch_reset();
    enum { PAD = 9000, LONG = 17000 };
    static char pad[PAD + 1], comment[LONG + 1], page[8 * PAD];
    memset(pad,'x',PAD);
    pad[PAD]='\0';
    memset(comment,'x',LONG);
    comment[LONG]='\0';
    snprintf(page,sizeof(page),
        "<p id=out></p><script>var order=[];function note(n){order.push(n);"
        "document.getElementById('out').textContent=order.join('|')}"
        "addEventListener('error',e=>note('error '+e.message))</script>"
        "<script type=module>import s from 'data:text/javascript,export default 7;//%sstatic-end';note('static '+s);"
        "import('DATA:text/javascript,export default 8;//%sdynamic-end').then(m=>note('dynamic '+m.default),"
        "e=>note('dynamic failed '+e.message.slice(0,30)))</script>"
        "<script type=module src=\"data:text/javascript,note(%%27src%%27);//%ssrc-end\"></script>"
        "<script type=module src=\"data:text/javascript,/*%s*/note(;\"></script>",pad,pad,pad,comment);
    loop_page(page);
    check(loop_settle() && request_land("static-end") && request_land("src-end") && request_land("*/note(;") &&
          loop_settle() && g.page.tree!=NULL && script_rebuild(),
          "modules: a page of long data: modules settles, each fetched once");
    check(probe_text_is("out","static 7|dynamic 8|src|error Uncaught SyntaxError: unexpected token in expression: ';'"),
          "modules: a long data: module runs imported statically, dynamically and as a src, and one that does not "
          "compile throws its own SyntaxError, past the comment a cut name would leave unclosed");
    const char *record=request_record_text();
    check(strstr(record,"cannot resolve")==NULL && strstr(record,"bare name")==NULL &&
          strstr(record,"FAILED script data:text/javascript,/*xxx")!=NULL,
          "modules: no long data: URL is taken for a name no module has, and the one that does not compile is "
          "on the record");
    check(strstr(record,"request GET data:text/javascript,export default 7;//xxx")!=NULL &&
              strstr(record,"...(8910 more bytes)...xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxstatic-end: 200")!=NULL &&
              strlen(record)<6000,
          "modules: the record holds each long data: address by its start and its end");
    request_drop();
}

/* The index line a kept page's folder holds for `url` of `kind` (diag.h):
 * its number and whether it came, false when there is none. */
static bool kept_line(const char *index, const char *kind, const char *url, unsigned *n, bool *came) {
    char want[256];
    snprintf(want,sizeof(want),"\t%s\t%s\t",kind,url);
    const char *at=index!=NULL ? strstr(index,want) : NULL;
    if(at==NULL) return false;
    const char *start=at;
    while(start>index && start[-1]!='\n') start--;
    *n=(unsigned)strtoul(start,NULL,10);
    *came=!strncmp(at+strlen(want),"came\t",5);
    return true;
}

/* A page's modules KEPT (diag.h, a `module` line): an entry and its
 * import as they land, a dynamic import fetched inside its task, and a
 * module whose server refused it, each with the source the loader read,
 * or a line and no file. Keeping is the census's view of a page; a replay
 * reads the lines and serves none (REPLAY.md § 3). */
static void module_keep_case(void) {
    keep_begin(true);
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/m/a.js",200,MODULE_JS,"import {b} from './b.js';note('a'+b);");
    fake_answer("GET","http://fixture.test/m/b.js",200,MODULE_JS,"export const b='B';");
    fake_answer("GET","http://fixture.test/m/dyn.js",200,MODULE_JS,"export default 'dyn';");
    fake_answer("GET","http://fixture.test/m/gone.js",404,MODULE_JS,"no such module");
    module_page("<script type=module src=/m/a.js></script><script type=module src=/m/gone.js></script>"
        "<script type=module>import('/m/dyn.js').then(m=>note(m.default))</script>");
    check(loop_settle() && request_land("/m/a.js") && request_land("/m/gone.js") && request_land("/m/b.js") &&
          loop_settle() && g.page.tree!=NULL && script_rebuild() && strstr(element_text("out"),"aB")!=NULL &&
          strstr(element_text("out"),"dyn")!=NULL,
          "module keep: the page's modules run, its dynamic import among them");
    kept_done();
    char base[64], path[128];
    snprintf(base,sizeof(base),"/tmp/kept/fixture.test-%04u",(unsigned)yonder_diag_seq(g.page.diag));
    snprintf(path,sizeof(path),"%s.d/index",base);
    const char *index=fake_text(path);
    unsigned n=0; bool came=false;
    check(index!=NULL && has(index,"# script, sheet, module:") && has(index,"a replay does not serve modules"),
          "module keep: the index's header names the module's line and that a replay serves none");
    const struct { const char *url, *source; } kKept[]={
        {"http://fixture.test/m/a.js","import {b} from './b.js';note('a'+b);"},
        {"http://fixture.test/m/b.js","export const b='B';"},
        {"http://fixture.test/m/dyn.js","export default 'dyn';"}};
    for(size_t i=0;i<sizeof(kKept)/sizeof(kKept[0]);i++) {
        bool found=kept_line(index,"module",kKept[i].url,&n,&came);
        snprintf(path,sizeof(path),"%s.d/%u.js",base,n);
        char what[160];
        snprintf(what,sizeof(what),"module keep: %s has a line saying it came, and its source as a file",kKept[i].url);
        check(found && came && fake_text(path)!=NULL && !strcmp(fake_text(path),kKept[i].source),what);
    }
    bool found=kept_line(index,"module","http://fixture.test/m/gone.js",&n,&came);
    snprintf(path,sizeof(path),"%s.d/%u.js",base,n);
    check(found && !came && fake_text(path)==NULL,"module keep: a module its server refused has a line and no file");
    check(index!=NULL && has(index,"\tmodule\thttp://fixture.test/m/a.js\tcame\thttp://fixture.test/m/a.js\t\t2147483"),
          "module keep: a line carries the map's token as the job's identity");
    request_drop();
    keep_end();
}

static void module_cases(void) {
    module_keep_case();
    module_data_case();
    module_place_case();
    module_overflow_case();
    module_graph_case();
    module_order_case();
    module_dynamic_case();
#ifndef YONDER_HOST_FAKES_ONLY
    module_meta_resolve_case();
#endif
    module_classic_import_case();
    module_failure_case();
    static void (*const await_cases[])(void) = {
        module_late_failure_case, module_top_level_await_case, module_await_catch_case,
        module_await_throw_case, module_await_import_case, module_await_navigation_case,
        module_await_message_case,
    };
    module_await_cases_forced(await_cases, sizeof(await_cases)/sizeof(await_cases[0]));
    module_preload_case();
    module_takeover_case();
    module_no_content_case();
    module_modern_off_case();
    import_map_case();
    import_map_failure_case();
    import_map_merge_case();
    import_map_started_case();
    import_map_base_case();
}
