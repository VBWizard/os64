/* A DOCUMENT A SCRIPT MADE TAKES open(), write() AND close() (libdom
 * implementation.c § THE WRITER; LIBDOM.md § Documents of their own): the
 * lifecycle a cell at a time, with what Firefox 161 answered for each; the
 * events close() fires, in order and before it returns; what open() erases
 * and removes; readyState and compatMode; the guard against a write from a
 * reaction the write caused, and a MutationObserver's write after it;
 * scripts that never run; XML; a stream into an element moved into the
 * page, and the radio group and select it lands in; a refusal; no
 * allocation per write; frames on (a cluster) and off; departure and drain
 * with a writer open; a refused open that keeps the document's mode; a
 * cluster freed with writers open and no drain; and every allocation open,
 * write and close make, refused in turn. */

#define MW_ASSERT STORAGE_ASSERT

static unsigned made_refusals_told;
static void made_refused(void *opaque, const char *sentence)
{
    (void)opaque;
    if (sentence != NULL && sentence[0] != '\0') made_refusals_told++;
}

/* A modern binding over the fixture's page: the one whose listener carries
 * mutation observers and custom elements (libdom core.c). */
static DomFixture made_fixture(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.shadow_trees = true;
    options.url = "https://example.test/dir/page.html";
    return fixture_new(&options);
}

/* N, O and C, and the moves between them (Firefox a#1 to a#3, a#8, a#11). */
static void made_write_lifecycle_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('t');"
        "assert(d.close()===undefined&&d.readyState==='complete'&&d.title==='t','close before open does nothing');"
        "d.write('<p id=a>one');"
        "assert(d.readyState==='loading','a write with no open opens it');"
        "assert(d.doctype===null,'the old children went');"
        "assert(d.documentElement.outerHTML==='<html><head></head><body><p id=\"a\">one</p></body></html>',"
        "'and the text was parsed: '+d.documentElement.outerHTML);"
        "d.write('<di');d.write('v id=b>tw','o</div>');"
        "assert(d.getElementById('b').textContent==='two','a tag split between writes, and two arguments');"
        "d.writeln('<i id=c>x');assert(d.getElementById('c').textContent==='x\\n','writeln ends a line');"
        "d.write();assert(d.body.lastChild.id==='c','a write of nothing parses nothing');"
        "var old=d.getElementById('b');"
        "assert(d.open()===d&&d.firstChild===null&&d.readyState==='loading','open again: d, emptied, loading');"
        "d.write('<p id=n>new');"
        "assert(old.textContent==='two'&&d.getElementById('n').textContent==='new',"
        "'the old parser writes nothing more');"
        "d.close();assert(d.readyState==='complete'&&d.getElementById('n'),'close ends it');"
        "assert(d.close()===undefined,'a second close does nothing');"
        "d.write('<p id=r>');assert(d.readyState==='loading'&&d.getElementById('n')===null&&d.getElementById('r'),"
        "'a write after close opens it again, empty');"
        "d.write('a','b','c','d','<i id=five>e','f');assert(d.getElementById('five').textContent==='ef',"
        "'more arguments than the binding holds without an allocation');"
        "d.write('<p id=u>a\\u0000b\\ud800c');"
        "assert(d.getElementById('u').textContent==='a\\ufffdb\\ufffdc',"
        "'a NUL and a lone surrogate replaced, as the page\\'s own write replaces them');"
        "d.close();",
        "made write: the lifecycle");
    /* The old parser goes at a reopen: nothing it held is held any more
     * (libhtml's census counts a parser's reference as a hold). */
    os64_html_census_t census;
    os64_html_census(f.document, &census);
    size_t held = census.nodes.held;
    dom_script(&f,
        "var e=document.implementation.createHTMLDocument('');e.open();e.write('<div><p>x');e.open();",
        "made write: a reopen after an open element");
    os64_html_census(f.document, &census);
    check(census.nodes.held == held, "made write: a reopen lets go of what the old parser held");
    /* The drain frees a writer left open; the trees stay. */
    dom_script(&f, "e.write('<b>left open');", "made write: a writer left open");
    check(f.binding->writers != NULL, "made write: the writer is the binding's");
    os64_dom_drain(f.binding);
    check(f.binding->writers == NULL, "made write: the drain frees the writers");
    fixture_free(&f);
}

/* close()'s events: synchronous, Firefox's order, no load (Firefox a#5),
 * and a listener that opens, writes or closes again. */
static void made_write_event_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');d.open();var log=[];"
        "d.addEventListener('readystatechange',e=>log.push('rs:'+d.readyState+':'+e.bubbles+':'+e.isTrusted));"
        "d.addEventListener('DOMContentLoaded',e=>log.push('dcl:'+d.readyState+':'+e.bubbles+':'+e.cancelable));"
        "d.addEventListener('load',()=>log.push('load'));window.addEventListener('DOMContentLoaded',()=>log.push('win'));"
        "d.write('<p>');assert(log.length===0,'a write fires nothing');d.close();log.push('after');"
        "assert(log.join()==='rs:interactive:false:true,dcl:interactive:true:false,rs:complete:false:true,after',"
        "'the order: '+log.join());",
        "made write: close's events");
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');d.open();var log=[];"
        "d.addEventListener('readystatechange',()=>{log.push(d.readyState);if(d.readyState==='interactive'){"
        "assert(d.close()===undefined,'close inside close does nothing');d.write('<p id=again>');}});"
        "d.addEventListener('DOMContentLoaded',()=>log.push('dcl'));d.close();"
        "assert(log.join()==='interactive','a reopen in a listener ends the rest: '+log.join());"
        "assert(d.readyState==='loading'&&d.getElementById('again'),'and leaves the new parser open');"
        "d.close();assert(d.readyState==='complete');",
        "made write: a listener reopens it");
    fixture_free(&f);
}

/* open()'s steps: listeners and handlers erased on the document and every
 * descendant, the window's kept; every child removed (Firefox a#4). */
static void made_write_open_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');var hits=0,win=0;var b=d.body;"
        "d.addEventListener('x',()=>hits++);d.addEventListener('x',()=>hits++,true);b.addEventListener('x',()=>hits++);"
        "d.onclick=()=>hits++;b.onclick=()=>hits++;b.setAttribute('onkeydown','hits++');"
        "var s=b.attachShadow({mode:'open'}).appendChild(d.createElement('i'));s.addEventListener('x',()=>hits++);"
        "window.addEventListener('x',()=>win++);"
        "var mo=new MutationObserver(()=>{});mo.observe(d,{childList:true});"
        "assert(d.open()===d);"
        "d.dispatchEvent(new Event('x'));b.dispatchEvent(new Event('x',{bubbles:true}));s.dispatchEvent(new Event('x'));"
        "d.dispatchEvent(new Event('click'));b.dispatchEvent(new Event('click'));"
        "assert(hits===0,'every listener and handler is gone: '+hits);"
        "assert(d.onclick===null&&b.onclick===null&&b.onkeydown===null,'the handlers read null');"
        "window.dispatchEvent(new Event('x'));assert(win===1,'the window keeps its own');"
        "var recs=mo.takeRecords();"
        "assert(recs.length===2&&recs.every(r=>r.removedNodes.length===1),'a record a child removed: '+recs.length);"
        "assert(d.childNodes.length===0&&d.documentElement===null&&b.parentNode.parentNode===null,'every child is gone');"
        "d.addEventListener('y',()=>hits++);d.dispatchEvent(new Event('y'));assert(hits===1,'a listener added after works');"
        "d.close();",
        "made write: open erases and removes");
    fixture_free(&f);
}

/* readyState and compatMode as the writing leaves them (Firefox a#1, a#5,
 * a#6), and a meta charset that changes nothing. */
static void made_write_mode_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');"
        "assert(d.compatMode==='CSS1Compat'&&d.readyState==='complete','as made');"
        "d.open();assert(d.compatMode==='CSS1Compat','open: no-quirks');"
        "d.write('<p>');assert(d.compatMode==='BackCompat','no doctype: quirks');"
        "d.close();assert(d.compatMode==='BackCompat','and after close');"
        "d.open();d.write('<!DOCTYPE html><meta charset=windows-1252>');"
        "assert(d.compatMode==='CSS1Compat'&&d.characterSet==='UTF-8','a doctype; the charset stays');"
        "d.close();assert(d.compatMode==='CSS1Compat');"
        "d.open();d.write('<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01 Transitional//EN\">');d.close();"
        "assert(d.compatMode==='BackCompat','4.01 Transitional with no system id');"
        "d.open();d.close();assert(d.compatMode==='BackCompat','nothing written: quirks at the end');"
        "d.open();assert(d.compatMode==='CSS1Compat','open: no-quirks again');d.close();"
        "assert(d.currentScript===null,'no current script');",
        "made write: readyState and compatMode");
    fixture_free(&f);
}

/* A written script never runs: inline or src, in the made document or
 * written into an element moved into the page, nor when appended again
 * (Firefox b). XML throws (Firefox a#7). noscript is markup (Q1). */
static void made_write_script_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, MW_ASSERT
        "window.ran=0;var d=document.implementation.createHTMLDocument('');"
        "d.write('<div id=m><script>window.ran++<\\/script>');var m=d.getElementById('m');"
        "document.body.appendChild(m);d.write('<script>window.ran++<\\/script><script src=\"x.js\"><\\/script>');"
        "var all=m.querySelectorAll('script');assert(all.length===3&&all[1].ownerDocument===document,'written into the page');"
        "for(var s of all){s.remove();document.body.appendChild(s);}"
        "d.write('<noscript><b id=ns>markup</b></noscript>');d.close();"
        "assert(window.ran===0,'none ran');assert(document.getElementById('ns').tagName==='B','noscript is markup');",
        "made write: scripts never run");
    check(f.binding != NULL, "made write: the binding stays");
    dom_script(&f, MW_ASSERT
        "var x=document.implementation.createDocument(null,'r');"
        "throws('InvalidStateError',()=>x.open());throws('InvalidStateError',()=>x.write('<p>'));"
        "throws('InvalidStateError',()=>x.writeln('<p>'));throws('InvalidStateError',()=>x.close());"
        "assert(x.documentElement.localName==='r','an XML document is untouched');",
        "made write: XML throws");
    fixture_free(&f);
}

/* The stream into an element moved into the page (Firefox c): new nodes
 * go where it is now, a MutationObserver there sees them, and the window's
 * collections and ids find them; and the radio group and select a written
 * control lands in AFTER its live peers read as HTML says, at once and
 * after the model's rebuild (the DEBTS row's streamed append case). */
static void made_write_moved_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    os64_page_t *model = os64_page_build(f.document, "https://example.test/", NULL, f.state);
    check(model != NULL, "made write: a model before");
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');d.write('<div id=m>first');"
        "var m=d.getElementById('m');document.getElementById('box').appendChild(m);"
        "globalThis.recs=[];new MutationObserver(r=>recs.push(...r)).observe(m,{childList:true});"
        "d.write('<p id=n>second</p><img id=pic src=\"a.png\">');"
        "assert(document.getElementById('n').parentNode===m&&document.getElementById('n').ownerDocument===document,"
        "'a node made under the moved element is the page\\'s');"
        "assert(document.images.namedItem('pic')!==null,'and the window\\'s collections find it');"
        "globalThis.d=d;"
        /* The streamed append case: a checked radio after a checked peer of
         * its group, a selected option after a selected one. */
        "var f=document.getElementById('form');d.write('<span id=into>');var into=document.getElementById('into');"
        "f.appendChild(into);d.write('<input type=radio name=g id=r3 checked>');"
        "assert(document.getElementById('r3').checked&&!document.getElementById('r1').checked,"
        "'the written radio wins its group at once');"
        "d.write('<select id=ms><option id=m1 selected>a<option id=m2 selected>b</select>');"
        "assert(document.getElementById('ms').selectedIndex===1,'the last selected option is the select\\'s');"
        "d.close();",
        "made write: into an element moved into the page");
    dom_script(&f, MW_ASSERT
        "assert(recs.length===4&&recs[0].addedNodes[0].id==='n'&&recs[1].addedNodes[0].id==='pic'&&"
        "recs[3].removedNodes[0].id==='into','a record a node, delivered after the write: '+recs.length);"
        "assert(d.readyState==='complete');",
        "made write: the observer's records");
    os64_page_t *fresh = model != NULL ? os64_page_rebuild(model) : NULL;
    check(model == NULL || fresh != NULL, "made write: the model rebuilt");
    dom_script(&f, MW_ASSERT
        "assert(document.getElementById('r3').checked&&!document.getElementById('r1').checked,'after the rebuild');"
        "assert(document.getElementById('ms').selectedIndex===1,'the select after the rebuild');",
        "made write: the streamed append case after the rebuild");
    os64_page_free(fresh);
    os64_page_free(model);
    fixture_free(&f);
}

/* The guard (point 7): a write, open or close from a constructor, an
 * attributeChangedCallback or a connectedCallback the write's reactions
 * run throws InvalidStateError (Firefox b), while another document's
 * writer may open, write and close there (point 8); a MutationObserver's
 * callback, after the write, may write (Firefox c#12). */
static void made_write_reentrancy_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');var d2=document.implementation.createHTMLDocument('');"
        "globalThis.d=d;globalThis.d2=d2;globalThis.seen=[];"
        "d.write('<div id=m>');var m=d.getElementById('m');document.body.appendChild(m);"
        "function tryall(where){for(var op of ['write','open','close'])"
        "try{op==='write'?d.write('<b>'):d[op]();seen.push(where+':'+op+':ok')}catch(e){seen.push(where+':'+op+':'+e.name)}"
        "d2.open();d2.write('<i id=z'+where+'>');d2.close();}"
        "customElements.define('x-w',class extends HTMLElement{constructor(){super();tryall('ctor')}"
        "static get observedAttributes(){return['a']}attributeChangedCallback(){tryall('attr')}"
        "connectedCallback(){tryall('conn')}});"
        "d.write('<x-w a=1></x-w>');"
        "assert(m.firstChild&&m.firstChild.localName==='x-w','the element was written');"
        "for(var w of ['ctor','attr','conn']){for(var op of ['write','open','close'])"
        "assert(seen.indexOf(w+':'+op+':InvalidStateError')>=0,w+' '+op+': '+seen.join());"
        "}"
        "assert(d.readyState==='loading','the guard changed nothing');"
        "var once=false;new MutationObserver(()=>{if(!once){once=true;d.write('<s id=frommo>')}})"
        ".observe(m,{childList:true});d.write('<u></u>');",
        "made write: a reaction's write throws");
    dom_script(&f, MW_ASSERT
        "assert(document.getElementById('frommo')&&document.getElementById('frommo').parentNode.id==='m',"
        "'an observer\\'s callback writes');"
        "assert(d2.readyState==='complete'&&d2.getElementById('zconn'),"
        "'another document opened, written and closed inside a reaction');"
        "d.close();",
        "made write: an observer writes after");
    fixture_free(&f);
}

/* A refusal of the parse (Q3): the write that met it throws, the tree keeps
 * what was parsed, the host is told once, later writes are ignored until
 * close() or open(). Here the page's own depth limit. */
static void made_write_refusal_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    f.binding->options.refused = made_refused;
    made_refusals_told = 0;
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');var name='none';"
        "try{d.write('<div>'.repeat(100000))}catch(e){name=e.name}"
        "assert(name!=='none','the write that met the refusal threw');"
        "var kept=d.getElementsByTagName('div').length;assert(kept>0,'what was parsed stays');"
        "d.write('<p id=after>');assert(d.getElementById('after')===null,'a later write is ignored');"
        "assert(d.readyState==='loading');d.close();assert(d.readyState==='complete','close still ends it');"
        "d.write('<p id=again>');assert(d.getElementById('again'),'and a new parser takes writes');d.close();",
        "made write: a refusal");
    check(made_refusals_told == 1, "made write: the host is told of the refusal once");
    fixture_free(&f);
}

/* The steady state allocates nothing per write (point 6): 1,000 small ASCII
 * writes make no allocation of the binding's, and of the engine's and the
 * parser's only the tree's own storage: the chunks nodes are carved from
 * (libhtml d_permanent, geometric to 256 KiB) and one block a new text node
 * keeps its bytes in (libhtml h_text_put, DOM.md's "grow in place"), which a
 * page's parse makes as well. Whole markup, a tag split between two writes,
 * text into an open text node and elements alone. Measured as the
 * difference between a run of 1,000 and a run of none, so the script's own
 * compile cancels out. */
static void made_write_allocation_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');d.write('<div id=m>');"
        "document.body.appendChild(d.getElementById('m'));"
        "globalThis.whole=n=>{for(var i=0;i<n;i++)d.write('<b>x</b>')};"
        "globalThis.split=n=>{for(var i=0;i<n;i++){d.write('<i');d.write('>y</i>')}};"
        "globalThis.elements=n=>{for(var i=0;i<n;i++)d.write('<span></span>')};"
        "globalThis.text=n=>{for(var i=0;i<n;i++)d.write('z')};"
        "whole(20);split(20);elements(20);text(20);globalThis.d=d;",
        "made write: a stream, warmed");
    static const struct { const char *none, *many; size_t text_nodes; } kRuns[] = {
        {"whole(0)", "whole(1000)", 1000}, {"split(0)", "split(1000)", 1000},
        {"elements(0)", "elements(1000)", 0}, {"text(0)", "text(1000)", 0},
    };
    for (size_t r = 0; r < sizeof(kRuns) / sizeof(kRuns[0]); r++) {
        size_t engine[2], binding[2], bytes[2];
        for (size_t k = 0; k < 2; k++) {
            size_t engine_from = attempts, binding_from = dom_attempts, bytes_from = f.document->arena_bytes;
            dom_script(&f, k ? kRuns[r].many : kRuns[r].none, "made write: a measured run");
            engine[k] = attempts - engine_from;
            binding[k] = dom_attempts - binding_from;
            bytes[k] = f.document->arena_bytes - bytes_from;
        }
        /* The chunks, and the open text node's block, grown by doubling. */
        size_t chunks = bytes[1] / (64 * 1024) + 8, made = engine[1] - engine[0];
        check(binding[1] == binding[0], "made write: 1,000 writes make no allocation of the binding's");
        check(made >= kRuns[r].text_nodes && made - kRuns[r].text_nodes <= chunks,
              "made write: 1,000 writes allocate only the tree's own storage");
        if (binding[1] != binding[0] || made < kRuns[r].text_nodes || made - kRuns[r].text_nodes > chunks)
            fprintf(stderr, "made write %s: binding %zu, engine %zu, arena +%zu bytes\n", kRuns[r].many,
                    binding[1] - binding[0], made, bytes[1]);
    }
    dom_script(&f, "d.close()", "made write: the stream closed");
    fixture_free(&f);
}

/* Q5's number, for the DEBTS row on text told a character at a time: one
 * 4 KiB text write into an element in the page, with no observer and under
 * a characterData observer (its records and the binding's allocations),
 * beside the same write in a classic binding, which installs no listener
 * (libdom core.c), and the same 4 KiB parsed by innerHTML, which tells its
 * text once. Host time, the mean of eight; printed, not judged. */
static double made_now_us(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec * 1e6 + (double)now.tv_nsec / 1e3;
}

static double made_timed(DomFixture *f, const char *source, const char *name)
{
    double from = made_now_us();
    dom_script(f, source, name);
    return (made_now_us() - from) / 8;
}

static const char kTellCostSetup[] =
    "var d=document.implementation.createHTMLDocument('');d.write('<p id=t>a');"
    "var t=d.getElementById('t');document.body.appendChild(t);globalThis.d=d;"
    "globalThis.text='x'.repeat(4096);globalThis.records=0;"
    "globalThis.w4k=()=>{for(var i=0;i<8;i++)d.write(text)};w4k();";

static void made_write_tell_cost_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, kTellCostSetup, "made write: a 4 KiB text write in a classic binding, warmed");
    double classic = made_timed(&f, "w4k()", "made write: 4 KiB, no listener");
    dom_script(&f, "d.close()", "made write: the classic stream closed");
    fixture_free(&f);
    f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, MW_ASSERT
        "var d=document.implementation.createHTMLDocument('');d.write('<p id=t>a');"
        "var t=d.getElementById('t');document.body.appendChild(t);globalThis.d=d;"
        "globalThis.text='x'.repeat(4096);globalThis.mo=new MutationObserver(()=>{});globalThis.records=0;"
        "globalThis.box=document.createElement('div');"
        "globalThis.w4k=o=>{for(var i=0;i<8;i++){if(o)mo.observe(t,{characterData:true,subtree:true});"
        "d.write(text);records+=mo.takeRecords().length;mo.disconnect();}};"
        "globalThis.inner=()=>{for(var i=0;i<8;i++)box.innerHTML='<p>'+text};w4k(false);inner();",
        "made write: a 4 KiB text write, warmed");
    double inner = made_timed(&f, "inner()", "made write: 4 KiB by innerHTML");
    double plain = made_timed(&f, "w4k(false)", "made write: 4 KiB, no observer");
    size_t binding_from = dom_attempts;
    double observed = made_timed(&f, "w4k(true)", "made write: 4 KiB, observed");
    size_t binding_made = (dom_attempts - binding_from) / 8;
    dom_script(&f, MW_ASSERT "assert(records===8*4096,'one record a character: '+records);d.close();",
               "made write: one record a character");
    printf("made write Q5 (host time, mean of 8): one 4 KiB text write: %.0f us with no observer, %.0f us under a "
           "characterData observer (4096 records, %zu binding allocations), %.0f us in a classic binding (no "
           "listener); innerHTML of the same: %.0f us\n", plain, observed, binding_made, classic, inner);
    fixture_free(&f);
}

/* Frames on: three windows of a cluster (test_dom_frame_message.inc's
 * fm_open). A same-origin child writes into the parent's made document,
 * whose writer is the parent's; a cross-realm call of write on another
 * window's document is refused; a made parser whose open element was moved
 * into the child's document is refused whole (MDW.1's foreign rule); a
 * child that departs with a writer open is abandoned, and the parent's
 * open and write of the child's document afterwards are served by a new
 * writer of the departed binding's; the drain frees what is left open. */
static void made_write_frames_cases(void)
{
    for (int policy = OS64_JS_TEARDOWN_FATAL; policy <= OS64_JS_TEARDOWN_RECLAIM; policy++) {
        CeFixture f;
        DBrowsingContext *c[5];
        os64_js_outcome_t out;
        if (!fm_open(&f, policy, 0, c)) { check(false, "made write frames: fixture"); ce_close(&f); continue; }
        fm_script(ce_realms[0],
            "globalThis.d=document.implementation.createHTMLDocument('');d.write('<div id=m>');",
            "made write frames: the parent opens one");
        fm_script(ce_realms[2],
            "PA.d.write('<p id=fromc>');"
            "let e;try{Document.prototype.write.call(PA.document,'x')}catch(x){e=x}"
            "assert(e&&e.name==='InvalidStateError'&&e.message.indexOf('another window')>=0,"
            "'another window\\'s document is that window\\'s: '+(e&&e.message));"
            "globalThis.dc=document.implementation.createHTMLDocument('');dc.write('<p id=inc>left open');",
            "made write frames: the child writes into the parent's");
        check(f.bindings[0]->writers != NULL && f.bindings[0]->writers->next == NULL && f.bindings[2]->writers != NULL,
              "made write frames: each writer is its arena's binding's");
        fm_script(ce_realms[0],
            "assert(d.getElementById('fromc'),'the child\\'s write reached the parent\\'s parser');"
            "PC.document.body.appendChild(d.getElementById('m'));let e;"
            "try{d.write('<i id=lost>')}catch(x){e=x}"
            "assert(e&&e.name==='NotSupportedError','an open element in another arena: '+(e&&e.name));"
            "d.write('<i id=ignored>');d.close();assert(d.readyState==='complete');"
            "globalThis.dc=PC.dc;",
            "made write frames: an open element in another binding's arena");
        check(d_browsing_context_discard(c[2], d_browsing_context_generation(c[2]), &out) == OS64_JS_OK &&
                  os64_dom_depart_finish(f.bindings[2], &out) == OS64_JS_OK && f.bindings[2]->writers == NULL,
              "made write frames: the child departs, its writer abandoned");
        fm_script(ce_realms[0],
            /* A departed binding's document is written and opened as
             * before its departure (Chrome 159, kit chrome_f36b_m.txt). */
            "assert(dc.write('<b>')===undefined&&dc.querySelector('b'),'a departed binding\\'s document is written');"
            "assert(dc.open()===dc&&!dc.getElementById('inc'),'a departed binding\\'s document is opened');"
            "dc.write('<p id=again>');"
            "globalThis.left=document.implementation.createHTMLDocument('');left.write('<p>left open at the drain');",
            "made write frames: after the departure");
        check(f.bindings[2]->writers != NULL && f.bindings[2]->writers->next == NULL,
              "made write frames: the departed binding holds the writer its document's open made");
        ce_close(&f);
    }
}

/* A refused open() of a closed quirks document leaves its mode: every one
 * of the binding's allocations the open makes refused in turn (the record,
 * the slot the erase readies for a handler attribute nobody has read), and
 * each refusal still reads BackCompat and complete, as Firefox's refused
 * open would leave it. */
static const char kRefusedOpenSetup[] = MW_ASSERT
    "globalThis.d=document.implementation.createHTMLDocument('');d.write('<body onclick=1><p>x');d.close();"
    "assert(d.compatMode==='BackCompat'&&d.readyState==='complete','a closed quirks document');"
    "globalThis.refused=0;globalThis.op=()=>{try{d.open()}catch(e){if(e.name!=='QuotaExceededError')throw e;"
    "refused++;assert(d.compatMode==='BackCompat'&&d.readyState==='complete'&&d.body!==null,"
    "'a refused open keeps the mode: '+d.compatMode)}};";

static void made_write_refused_open_cases(void)
{
    DomFixture f = made_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, kRefusedOpenSetup, "made write: a closed quirks document");
    size_t start = dom_attempts;
    dom_script(&f, "op()", "made write: an open measured");
    size_t count = dom_attempts - start;
    dom_script(&f, MW_ASSERT "assert(refused===0&&d.compatMode==='CSS1Compat','an open that is not refused');",
               "made write: an open not refused");
    fixture_free(&f);
    size_t refusals = 0;
    for (size_t cut = 1; cut <= count; cut++) {
        f = made_fixture();
        if (!fixture_ready(&f)) return;
        dom_script(&f, kRefusedOpenSetup, "made write: a closed quirks document");
        cut_arm(&binding_cut, dom_attempts + cut);
        dom_script(&f, "op()", "made write: an open refused");
        cut_disarm(&binding_cut);
        JSContext *ctx = os64_js_context(f.runtime, OS64_JS_ABI_ID, &(os64_js_outcome_t){0});
        JSValue global = JS_GetGlobalObject(ctx), value = JS_GetPropertyStr(ctx, global, "refused");
        int32_t n = 0;
        if (JS_ToInt32(ctx, &n, value) == 0 && n > 0) refusals++;
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, global);
        fixture_free(&f);
    }
    check(refusals >= 2, "made write: the record's and the erase's allocations were each refused");
}

/* A cluster freed with writers open and no drain (os64_dom_cluster_free
 * allows it): binding_free abandons them, or the group's free ends the
 * program. Surviving, with every allocation returned, is the pass. */
static void made_write_undrained_cases(void)
{
    CeFixture f;
    DBrowsingContext *c[5];
    if (!fm_open(&f, OS64_JS_TEARDOWN_RECLAIM, 0, c)) { check(false, "made write undrained: fixture"); ce_close(&f); return; }
    fm_script(ce_realms[0], "globalThis.d=document.implementation.createHTMLDocument('');d.write('<div><p>left open');",
              "made write undrained: the parent leaves one open");
    fm_script(ce_realms[2], "globalThis.dc=document.implementation.createHTMLDocument('');dc.write('<b>left open');",
              "made write undrained: a child leaves one open");
    check(f.bindings[0]->writers != NULL && f.bindings[2]->writers != NULL, "made write undrained: two writers open");
    os64_js_destroy(ce_runtime);
    ce_runtime = NULL;
    os64_dom_cluster_free(f.cluster);
    check(live == 0 && dom_live == 0 && !dom_allocations,
          "made write undrained: the cluster freed with no drain returns every allocation");
}

/* Every allocation open, write and close make, the binding's and the
 * engine's, refused in turn (test_dom_storage.inc's sweeps). */
static void made_write_allocation_sweep_cases(void)
{
    static const char *const kOperations[] = {
        "var d=document.implementation.createHTMLDocument('t');d.open()",
        "var d=document.implementation.createHTMLDocument('t');d.body.onclick=()=>0;d.body.setAttribute('onkeyup','1');"
        "d.write('<p id=a>one</p><div><b>two')",
        "var d=document.implementation.createHTMLDocument('');d.write('<div id=m>');"
        "document.body.appendChild(d.getElementById('m'));d.write('<p>a</p>','<i>b</i>','c','d','<s>e</s>');d.writeln('f')",
        "var d=document.implementation.createHTMLDocument('');d.open();var n=0;"
        "d.addEventListener('readystatechange',()=>n++);d.addEventListener('DOMContentLoaded',()=>n++);"
        "d.write('<p>\\u0000\\ud800');d.close()",
        "var d=document.implementation.createHTMLDocument('');d.write('<p>');d.open();d.write('<b>');d.close()",
    };
    binding_sweep("made write", kOperations, sizeof(kOperations) / sizeof(kOperations[0]), NULL);
    engine_sweep("made write", kOperations, sizeof(kOperations) / sizeof(kOperations[0]), NULL);
}

static void dom_made_write_cases(void)
{
    made_write_lifecycle_cases();
    made_write_event_cases();
    made_write_open_cases();
    made_write_mode_cases();
    made_write_script_cases();
    made_write_moved_cases();
    made_write_reentrancy_cases();
    made_write_refusal_cases();
    made_write_allocation_cases();
    made_write_tell_cost_cases();
    made_write_frames_cases();
    made_write_refused_open_cases();
    made_write_undrained_cases();
}
