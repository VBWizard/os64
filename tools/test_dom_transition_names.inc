/* The legacy event types and the transition events' names (event.c § THE
 * LEGACY TYPES, webanimation.c's TransitionEvent; TRANSITION_NAMES.md): who
 * hears a trusted animationend or transitionend by its webkit name, row
 * by row of the design's table (each row's Chrome case named in its
 * check), what os64_dom_listens answers, the handler properties' places
 * and names, TransitionEvent's and AnimationEvent's members, and the CSS
 * animation events made for a page that listens only by a legacy name.
 * The rows dispatch a trusted event through os64_dom_dispatch, as the
 * host's own events are dispatched; the CSS rows go through the update
 * step with the provider test_dom_webanimation.inc keeps. */

static const char tn_html[] =
    "<!doctype html><html><head><title>names</title></head><body>"
    "<div id=pa onwebkitanimationend=\"L.push('pa:'+event.type+':'+event.eventPhase)\"><p id=pt></p></div>"
    "<p id=st onanimationend=\"L.push('st std:'+event.type)\" "
    "onwebkitanimationend=\"L.push('st legacy:'+event.type)\"></p>"
    "<p id=bt onanimationend=\"L.push(\" onwebkitanimationend=\"L.push('bt legacy')\"></p>"
    "<p id=lt onWebkitAnimationEnd=\"L.push('lt:'+event.type+':'+event.eventPhase+':'+(this===event.currentTarget))\">"
    "</p>"
    "<svg id=sv><rect id=sr onwebkitAnimationEnd=\"L.push('svg:'+event.type)\"></rect></svg>"
    "<div id=box><p id=one></p></div>"
    "</body></html>";

/* A page showing `html`, its clocks p2b's. */
static DomFixture tn_fixture(const char *html)
{
    DomFixture f = {0};
    os64_html_options_t html_options = os64_html_options_default();
    html_options.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&html_options);
    if (!parser) return f;
    os64_html_parser_feed(parser, html, strlen(html));
    f.document = os64_html_parser_finish(parser);
    f.state = os64_page_state_create(f.document, 0);
    os64_js_config_t config = fixture_config();
    f.runtime = create_fixture(&config);
    os64_dom_options_t options = p2b_options(P2B_URL);
    os64_js_outcome_t outcome;
    if (f.runtime && f.state) f.binding = os64_dom_create(f.runtime, f.document, f.state, &options, &outcome);
    return f;
}

/* A trusted event of `type` dispatched by the host at the element `id`,
 * bubbling, as a CSS event does; the dispatch answers `status`
 * (OS64_JS_EXCEPTION when a handler it called threw, which is reported). */
static void tn_dispatch_answers(DomFixture *f, const char *id, const char *type, os64_js_status_t status,
                                const char *name)
{
    os64_dom_event_t event = {0};
    event.type = type;
    event.bubbles = true;
    os64_js_outcome_t outcome;
    os64_html_node_t *node = native_id(f->document->document, id);
    bool prevented = false;
    os64_js_status_t got = os64_dom_dispatch(f->binding, node, &event, &prevented, &outcome);
    if (got != status) fprintf(stderr, "%s: dispatch answered %d\n", name, got);
    check(node != NULL && got == status, name);
}

static void tn_dispatch(DomFixture *f, const char *id, const char *type, const char *name)
{
    tn_dispatch_answers(f, id, type, OS64_JS_OK, name);
}

/* One row of the table: a fresh A holding a fresh T (ids ra and rt), the
 * row's listeners set by `setup`, one trusted `type` at T answering
 * `status`, and what ran (L, each entry who:type:phase) checked against
 * `expected`. rec(who) makes a listener that records. */
static void tn_row_answers(DomFixture *f, const char *setup, const char *type, os64_js_status_t status,
                           const char *expected, const char *name)
{
    char source[4096];
    snprintf(source, sizeof(source),
             "document.getElementById('ra')?.remove();globalThis.L=[];"
             "globalThis.A=document.createElement('div');A.id='ra';"
             "globalThis.T=document.createElement('p');T.id='rt';A.append(T);document.body.append(A);"
             "globalThis.rec=who=>e=>L.push(who+':'+e.type+':'+e.eventPhase);%s",
             setup);
    p2b_script(f, source, name);
    tn_dispatch_answers(f, "rt", type, status, name);
    snprintf(source, sizeof(source), "assert(L.join()===%s,'ran: '+L.join());", expected);
    p2b_script(f, source, name);
}

static void tn_row(DomFixture *f, const char *setup, const char *type, const char *expected, const char *name)
{
    tn_row_answers(f, setup, type, OS64_JS_OK, expected, name);
}

/* Who hears what (TRANSITION_NAMES.md § Who hears what). */
static void tn_rows(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    DomFixture f = tn_fixture(tn_html);
    if (!fixture_ready(&f)) return;
    tn_row(&f, "T.addEventListener('animationend',rec('T'));", "animationend", "'T:animationend:2'",
           "transition names n01: a standard listener hears its own type");
    tn_row(&f, "T.addEventListener('webkitAnimationEnd',rec('T'));", "animationend", "'T:webkitAnimationEnd:2'",
           "transition names n02: a legacy listener alone hears the event by its legacy name");
    tn_row(&f, "T.addEventListener('animationend',rec('std'));T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'std:animationend:2'", "transition names n03: both listeners: the standard one only");
    tn_row(&f, "T.addEventListener('webkitAnimationEnd',rec('leg'));T.addEventListener('animationend',rec('std'));",
           "animationend", "'std:animationend:2'", "transition names n03b: both, the legacy one first: the standard");
    tn_row(&f, "T.onanimationend=rec('h');", "animationend", "'h:animationend:2'",
           "transition names n04: a standard handler");
    tn_row(&f, "T.onwebkitanimationend=rec('h');", "animationend", "'h:webkitAnimationEnd:2'",
           "transition names n05: a legacy handler alone");
    tn_row(&f, "T.onanimationend=rec('h');T.addEventListener('webkitAnimationEnd',rec('leg'));", "animationend",
           "'h:animationend:2'", "transition names n06: a standard handler and a legacy listener: the handler");
    tn_row(&f, "T.onwebkitanimationend=rec('h');T.addEventListener('animationend',rec('std'));", "animationend",
           "'std:animationend:2'", "transition names n07: a legacy handler and a standard listener: the listener");
    tn_row(&f, "T.onwebkitanimationend=rec('leg h');T.onanimationend=rec('std h');", "animationend",
           "'std h:animationend:2'", "transition names c23: a legacy handler and a standard handler: the standard");
    tn_row(&f, "T.onwebkitanimationend=rec('h');T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'h:webkitAnimationEnd:2,leg:webkitAnimationEnd:2'",
           "transition names n08: a legacy handler and a legacy listener, in list order");
    tn_row(&f, "T.addEventListener('webkitAnimationEnd',rec('leg'));T.onwebkitanimationend=rec('h');",
           "animationend", "'leg:webkitAnimationEnd:2,h:webkitAnimationEnd:2'",
           "transition names n08b: the handler set after the listener runs after it");
    tn_row(&f, "A.addEventListener('webkitAnimationEnd',rec('A'));", "animationend", "'A:webkitAnimationEnd:3'",
           "transition names n09: the parent's legacy listener, bubbling");
    tn_row(&f, "T.addEventListener('animationend',rec('T'));A.addEventListener('webkitAnimationEnd',rec('A'));",
           "animationend", "'T:animationend:2,A:webkitAnimationEnd:3'",
           "transition names n10: each object is asked alone");
    tn_row(&f, "A.addEventListener('webkitAnimationEnd',rec('A'),true);", "animationend",
           "'A:webkitAnimationEnd:1'", "transition names n12: the parent's legacy capture listener");
    tn_row(&f, "A.addEventListener('animationend',rec('std'),true);A.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'std:animationend:1'",
           "transition names n11: a capture listener of the standard type is found at the bubbling invoke too");
    tn_row(&f, "A.addEventListener('animationend',rec('std'));A.addEventListener('webkitAnimationEnd',rec('leg'),true);",
           "animationend", "'std:animationend:3'",
           "transition names n13: a bubble listener of the standard type is found at the capturing invoke");
    tn_row(&f, "T.addEventListener('animationend',rec('std'),true);T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'std:animationend:2'",
           "transition names n14: the target invoked twice, the standard type found both times");
    tn_row(&f, "T.addEventListener('animationend',rec('std'),{capture:true,once:true});"
               "T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'std:animationend:2,leg:webkitAnimationEnd:2'",
           "transition names n15: a once listener gone by the target's second invoke");
    tn_row(&f, "T.addEventListener('animationend',rec('std'),{capture:true,once:true});"
               "T.addEventListener('webkitAnimationEnd',rec('leg'),true);",
           "animationend", "'std:animationend:2'",
           "transition names n15b: the once listener found at the invoke it runs in");
    tn_row(&f, "T.addEventListener('animationend',e=>{L.push('T');A.removeEventListener('animationend',a)});"
               "const a=rec('A std');A.addEventListener('animationend',a);"
               "A.addEventListener('webkitAnimationEnd',rec('A leg'));",
           "animationend", "'T,A leg:webkitAnimationEnd:3'",
           "transition names n17: a listener removed before its object's invoke is not found");
    tn_row(&f, "const s=rec('std');T.addEventListener('animationend',s);T.removeEventListener('animationend',s);"
               "T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'leg:webkitAnimationEnd:2'", "transition names n18: one removed before is not found");
    tn_row(&f, "A.addEventListener('webkitAnimationEnd',e=>{L.push('cap:'+e.type+':'+e.eventPhase);"
               "A.addEventListener('animationend',rec('new'))},true);"
               "A.addEventListener('webkitAnimationEnd',rec('bub'));",
           "animationend", "'cap:webkitAnimationEnd:1,new:animationend:3'",
           "transition names n19: one added before the object's later invoke is found, and runs");
    tn_row(&f, "T.addEventListener('webkitAnimationEnd',e=>{L.push('one:'+e.type);"
               "T.addEventListener('animationend',rec('new'))});"
               "T.addEventListener('webkitAnimationEnd',rec('two'));",
           "animationend", "'one:webkitAnimationEnd,two:webkitAnimationEnd:2'",
           "transition names n20: one added during the invoke is beyond its cut");
    /* Each pass has its cut: a listener of the type an invoke is running,
     * added while it runs, waits for the next dispatch, in the pass under
     * the event's own type and in the twin's. */
    tn_row(&f, "T.addEventListener('animationend',e=>{L.push('one:'+e.type);"
               "T.addEventListener('animationend',rec('new'))});",
           "animationend", "'one:animationend'",
           "transition names: one added during the first pass does not run in it");
    tn_row(&f, "T.addEventListener('webkitAnimationEnd',e=>{L.push('one:'+e.type);"
               "T.addEventListener('webkitAnimationEnd',rec('new'))});",
           "animationend", "'one:webkitAnimationEnd'",
           "transition names: one added during the legacy pass does not run in it");
    tn_row(&f, "T.onanimationend=5;assert(T.onanimationend===null,'reads null');"
               "T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'leg:webkitAnimationEnd:2'", "transition names n21: a non-object handler is empty");
    /* A handler holding an object that is no function reads back as that
     * object and is found, so the event is not offered by its legacy name;
     * invoked, it does nothing, throws nothing and reports nothing, and the
     * listeners after it run (Chrome's answer). */
    tn_row(&f, "onerror=()=>L.push('onerror');globalThis.H={};T.onanimationend=H;"
               "if(T.onanimationend!==H)L.push('not read back');"
               "T.addEventListener('animationend',e=>{L.push('after:'+e.type);onerror=null});"
               "T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'after:animationend'", "transition names n22: an object handler is a handler");
    tn_row(&f, "T.onanimationend=rec('h');T.onanimationend=null;T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'leg:webkitAnimationEnd:2'", "transition names n23: a handler set to null is empty");
    tn_row(&f, "T.setAttribute('onanimationend',\"L.push('attr:'+event.type)\");"
               "T.addEventListener('webkitAnimationEnd',rec('leg'));",
           "animationend", "'attr:animationend'", "transition names n24: a content attribute is a handler");
    tn_row(&f, "T.setAttribute('onanimationend',\"L.push('attr:'+event.type)\");"
               "T.addEventListener('webkitAnimationEnd',rec('leg'),true);",
           "animationend", "'attr:animationend'",
           "transition names n24: an attribute not yet compiled is found at the capturing invoke");
    tn_row_answers(&f, "T.setAttribute('onanimationend','L.push(');T.addEventListener('webkitAnimationEnd',rec('leg'));",
                   "animationend", OS64_JS_EXCEPTION, "''",
                   "transition names n25: an attribute that does not compile is still a handler");
    /* A body that compiles as a function body but closes the function
     * early, so the wrapper hands back an object: the twin's slot fails,
     * and its report names the handler as HTML does, in lowercase. */
    {
        p2b_script(&f, "document.getElementById('ra')?.remove();globalThis.L=[];"
                       "globalThis.A=document.createElement('div');A.id='ra';"
                       "globalThis.T=document.createElement('p');T.id='rt';A.append(T);document.body.append(A);"
                       "T.setAttribute('onwebkitanimationend','}, 5, {');",
                   "transition names: a twin's attribute that is no function body");
        os64_dom_event_t event = {0};
        event.type = "animationend";
        event.bubbles = true;
        os64_js_outcome_t outcome = {0};
        bool prevented = false;
        os64_js_status_t got = os64_dom_dispatch(f.binding, native_id(f.document->document, "rt"), &event,
                                                 &prevented, &outcome);
        bool named = strstr(outcome.message, "onwebkitanimationend handler is not a function body") != NULL;
        if (!named) fprintf(stderr, "twin's failed body reported: %d '%s'\n", got, outcome.message);
        check(got == OS64_JS_EXCEPTION && named,
              "transition names: a twin's failed body is reported under its handler's lowercase name");
    }
    tn_row(&f, "T.setAttribute('onWebkitAnimationEnd',\"L.push('attr:'+event.type+':'+event.eventPhase)\");",
           "animationend", "'attr:webkitAnimationEnd:2'",
           "transition names n26: a legacy content attribute, its name in any case");
    tn_row(&f, "for(const t of ['webkitanimationend','WebkitAnimationEnd','webkitAnimationEnd'])"
               "T.addEventListener(t,rec(t));",
           "animationend", "'webkitAnimationEnd:webkitAnimationEnd:2'",
           "transition names n27: only the exact legacy name hears it");
    tn_row(&f, "T.addEventListener('webkitAnimationEnd',e=>{L.push('T');e.stopPropagation()});"
               "A.addEventListener('webkitAnimationEnd',rec('A'));",
           "animationend", "'T'", "transition names n30: a legacy listener stops propagation");
    tn_row(&f, "T.addEventListener('webkitAnimationEnd',e=>{globalThis.kept=e;L.push([e.type,e.isTrusted,"
               "e.target===T,e.currentTarget===T].join(':'))});",
           "animationend", "'webkitAnimationEnd:true:true:true'",
           "transition names n29: inside a legacy listener, the event under its legacy name");
    p2b_script(&f, "assert(kept.type==='animationend'&&kept.eventPhase===0,'after: '+kept.type);",
               "transition names n29: after the dispatch the event's own type is back");
    /* The document and the window: a listener each and the window's
     * handler (n31); and c15, the document's standard listener. */
    tn_row(&f, "globalThis.dl=rec('D');globalThis.wl=rec('W');"
               "document.addEventListener('webkitAnimationEnd',dl);window.addEventListener('webkitAnimationEnd',wl);"
               "window.onwebkitanimationend=rec('Wh');",
           "animationend", "'D:webkitAnimationEnd:3,W:webkitAnimationEnd:3,Wh:webkitAnimationEnd:3'",
           "transition names n31: the document's and the window's listeners and the window's handler");
    p2b_script(&f, "document.removeEventListener('webkitAnimationEnd',dl);"
               "window.removeEventListener('webkitAnimationEnd',wl);window.onwebkitanimationend=null;",
               "transition names n31: their listeners go");
    tn_row(&f, "T.addEventListener('animationend',rec('T'));globalThis.ds=rec('D std');globalThis.dg=rec('D leg');"
               "document.addEventListener('animationend',ds);document.addEventListener('webkitAnimationEnd',dg);",
           "animationend", "'T:animationend:2,D std:animationend:3'",
           "transition names c15: the document's standard listener, not its legacy one");
    p2b_script(&f, "document.removeEventListener('animationend',ds);"
               "document.removeEventListener('webkitAnimationEnd',dg);", "transition names c15: they go");
    /* The transition events: transitionend's twin, and no other. */
    tn_row(&f, "T.addEventListener('transitionrun',rec('run'));T.addEventListener('webkitTransitionEnd',rec('leg'));",
           "transitionrun", "'run:transitionrun:2'", "transition names n34: transitionrun has no twin");
    tn_dispatch(&f, "rt", "transitionend", "transition names n34: a transitionend at the same target");
    p2b_script(&f, "assert(L.join()==='run:transitionrun:2,leg:webkitTransitionEnd:2',L.join());",
               "transition names n34: another standard type does not count as found");
    tn_row(&f, "A.addEventListener('transitionend',rec('std'),true);A.addEventListener('webkitTransitionEnd',rec('leg'));",
           "transitionend", "'std:transitionend:1'", "transition names n35: transitionend found as animationend is");
    for (int i = 0; i < 3; i++) {
        static const char *const kNoTwin[] = {"transitionstart", "transitioncancel", "animationcancel"};
        static const char *const kNames[] = {"transition names: transitionstart has no twin",
                                             "transition names: transitioncancel has no twin",
                                             "transition names n33: animationcancel has no twin"};
        tn_row(&f, "for(const t of ['webkitTransitionStart','webkitTransitionCancel','webkitAnimationCancel',"
                   "'webkitTransitionEnd','webkitAnimationEnd'])T.addEventListener(t,rec(t));",
               kNoTwin[i], "''", kNames[i]);
    }
    tn_row(&f, "for(const t of ['webkitAnimationStart','webkitAnimationIteration'])T.addEventListener(t,rec('leg'));",
           "animationstart", "'leg:webkitAnimationStart:2'", "transition names n36: animationstart's twin");
    tn_dispatch(&f, "rt", "animationiteration", "transition names n36: an animationiteration");
    p2b_script(&f, "assert(L.join()==='leg:webkitAnimationStart:2,leg:webkitAnimationIteration:2',L.join());",
               "transition names n36: animationiteration's twin");
    /* A script's events are not offered again (n28), and one a script
     * makes under the legacy name is heard by that name alone (n28b). */
    p2b_script(&f, "L.length=0;T.addEventListener('webkitAnimationEnd',rec('leg'));"
               "T.dispatchEvent(new AnimationEvent('animationend',{bubbles:true}));"
               "assert(L.join()==='','untrusted: '+L.join());"
               "T.addEventListener('animationend',rec('std'));T.dispatchEvent(new Event('webkitAnimationEnd'));"
               "assert(L.join()==='leg:webkitAnimationEnd:2','its own type: '+L.join());",
               "transition names n28, n28b: only a trusted event is offered again");
    /* Parsed attributes on nodes no script has touched: the path makes a
     * wrapper for a legacy attribute as for the event's own. */
    p2b_script(&f, "document.getElementById('ra').remove();globalThis.L=[];", "transition names: a clean log");
    tn_dispatch(&f, "pt", "animationend", "transition names: at a wrapperless child");
    tn_dispatch(&f, "st", "animationend", "transition names: at both attributes");
    tn_dispatch_answers(&f, "bt", "animationend", OS64_JS_EXCEPTION,
                        "transition names: at a failed attribute and a legacy one");
    /* Its handler is in the error state now, and still found. */
    tn_dispatch(&f, "bt", "animationend", "transition names: at the failed attribute again");
    tn_dispatch(&f, "lt", "animationend", "transition names: at a legacy attribute in mixed case");
    tn_dispatch(&f, "sr", "animationend", "transition names: at an SVG element's legacy attribute");
    p2b_script(&f, "assert(L.join()==='pa:webkitAnimationEnd:3,st std:animationend,lt:webkitAnimationEnd:2:true,"
               "svg:webkitAnimationEnd',L.join());",
               "transition names: parsed attributes, the parent's and the SVG element's included");
    fixture_free(&f);
}

/* What os64_dom_listens answers (TRANSITION_NAMES.md § What
 * os64_dom_listens answers): a standard type with a twin answers for it. */
static void tn_listens(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    static const char *const kAll[] = {"animationstart", "animationend", "animationiteration", "animationcancel",
                                       "transitionrun", "transitionstart", "transitionend", "transitioncancel",
                                       "webkitAnimationStart", "webkitAnimationEnd", "webkitAnimationIteration",
                                       "webkitTransitionEnd"};
    bool none = true;
    for (size_t i = 0; i < sizeof(kAll) / sizeof(kAll[0]); i++) none = none && !os64_dom_listens(f.binding, kAll[i]);
    check(none, "transition names listens: a page listening for none of them hears none");
    check(os64_dom_listens(f.binding, "webkitAnimationCancel"), "transition names listens: a name that is no kind");
    p2b_script(&f, "globalThis.h=()=>{};document.getElementById('one').addEventListener('webkitAnimationEnd',h);",
               "transition names listens: a legacy listener");
    check(os64_dom_listens(f.binding, "animationend") && os64_dom_listens(f.binding, "webkitAnimationEnd"),
          "transition names listens: animationend answers for its twin's listener");
    check(!os64_dom_listens(f.binding, "animationstart") && !os64_dom_listens(f.binding, "animationcancel") &&
          !os64_dom_listens(f.binding, "transitionend"),
          "transition names listens: and no other type does");
    p2b_script(&f, "document.getElementById('one').removeEventListener('webkitAnimationEnd',h);"
               "window.onwebkittransitionend=h;", "transition names listens: a legacy handler on the window");
    check(!os64_dom_listens(f.binding, "animationend") && os64_dom_listens(f.binding, "transitionend") &&
          !os64_dom_listens(f.binding, "transitionrun") && !os64_dom_listens(f.binding, "transitioncancel"),
          "transition names listens: transitionend answers for its twin's handler");
    p2b_script(&f, "window.onwebkittransitionend=null;"
               "document.getElementById('two').setAttribute('onwebkitanimationiteration','');",
               "transition names listens: a legacy content attribute");
    check(os64_dom_listens(f.binding, "animationiteration") && !os64_dom_listens(f.binding, "transitionend"),
          "transition names listens: animationiteration answers for its twin's attribute");
    p2b_script(&f, "document.getElementById('two').removeAttribute('onwebkitanimationiteration');"
               "document.body.addEventListener('webkitAnimationStart',h);",
               "transition names listens: a legacy start listener");
    check(os64_dom_listens(f.binding, "animationstart") && !os64_dom_listens(f.binding, "animationiteration"),
          "transition names listens: animationstart answers for its twin's");
    fixture_free(&f);
}

/* The handler properties (TRANSITION_NAMES.md § The handler properties). */
static void tn_handlers(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    p2b_script(&f,
        "const names=['ontransitionrun','ontransitionstart','ontransitionend','ontransitioncancel',"
        "'onwebkitanimationstart','onwebkitanimationend','onwebkitanimationiteration','onwebkittransitionend'];"
        "const el=document.createElement('div');"
        "for(const n of names){"
        "const d=Object.getOwnPropertyDescriptor(window,n);"
        "assert(d&&d.enumerable&&d.configurable&&typeof d.get==='function'&&typeof d.set==='function',n+' on window');"
        "assert(d.get.name==='get '+n&&d.set.name==='set '+n,n+' accessor names');"
        "assert(Object.getOwnPropertyDescriptor(Document.prototype,n),n+' on Document.prototype');"
        "assert(Object.getOwnPropertyDescriptor(HTMLElement.prototype,n)&&Object.getOwnPropertyDescriptor(SVGElement.prototype,n),"
        "n+' on HTMLElement.prototype and SVGElement.prototype');"
        "assert(!Object.getOwnPropertyDescriptor(Element.prototype,n),n+' not on Element.prototype');"
        "assert(window[n]===null&&document[n]===null&&el[n]===null,n+' reads null');}"
        "for(const n of ['onwebkitAnimationEnd','onwebkitTransitionEnd','onWebkitAnimationStart'])"
        "assert(!(n in window)&&!(n in el),n+' is no property');"
        "const f=()=>1;el.onwebkittransitionend=f;assert(el.onwebkittransitionend===f,'set and read');"
        "el.setAttribute('onwebkitanimationend','return 7');"
        "assert(typeof el.onwebkitanimationend==='function'&&el.onwebkitanimationend.name==='onwebkitanimationend',"
        "'the attribute reflects to the property, its function named for it');"
        "const b=()=>2;document.body.onwebkitanimationend=b;"
        "assert(window.onwebkitanimationend===null&&document.body.onwebkitanimationend===b,"
        "'the body\\'s legacy handler is its own');document.body.onwebkitanimationend=null;",
        "transition names f01, f01b, f05, f06: the handler properties");
    fixture_free(&f);
}

/* TransitionEvent and AnimationEvent (TRANSITION_NAMES.md § TransitionEvent). */
static void tn_interfaces(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    os64_dom_options_t options = p2b_options(P2B_URL);
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    p2b_script(&f,
        "assert(TransitionEvent.length===1&&TransitionEvent.name==='TransitionEvent','length and name');"
        "const w=Object.getOwnPropertyDescriptor(window,'TransitionEvent');"
        "assert(w.writable&&!w.enumerable&&w.configurable,'the window property');"
        "assert(Object.getPrototypeOf(TransitionEvent.prototype)===Event.prototype&&"
        "Object.getPrototypeOf(TransitionEvent)===Event,'inherits Event');"
        "assert(Object.keys(TransitionEvent.prototype).join()==='propertyName,elapsedTime,pseudoElement',"
        "Object.keys(TransitionEvent.prototype).join());"
        "for(const k of ['propertyName','elapsedTime','pseudoElement']){"
        "const d=Object.getOwnPropertyDescriptor(TransitionEvent.prototype,k);"
        "assert(d.enumerable&&d.configurable&&typeof d.get==='function'&&d.set===undefined&&"
        "d.get.name==='get '+k,k+' getter');}"
        "const e=new TransitionEvent('transitionend');"
        "assert(Object.getOwnPropertyNames(e).join()==='isTrusted','own: '+Object.getOwnPropertyNames(e).join());"
        "assert(e instanceof TransitionEvent&&e instanceof Event&&e.type==='transitionend'&&!e.bubbles&&!e.isTrusted,"
        "'an event');"
        "assert(e.propertyName===''&&e.elapsedTime===0&&e.pseudoElement==='','defaults');"
        "const c=new TransitionEvent('x',{propertyName:5,elapsedTime:'2.5',pseudoElement:null,bubbles:true});"
        "assert(c.propertyName==='5'&&c.elapsedTime===2.5&&c.pseudoElement==='null'&&c.bubbles,'converted');"
        "const n=new TransitionEvent('x',null);assert(n.propertyName===''&&n.elapsedTime===0,'a null init');"
        "throws('TypeError',()=>new TransitionEvent());"
        "throws('TypeError',()=>new TransitionEvent('x',{elapsedTime:NaN}));"
        "throws('TypeError',()=>new TransitionEvent('x',{elapsedTime:Infinity}));"
        "throws('TypeError',()=>new TransitionEvent('x',5));"
        "throws('TypeError',()=>TransitionEvent('x'));"
        "const order=[];new TransitionEvent('x',{get pseudoElement(){order.push('p')},"
        "get propertyName(){order.push('n')},get elapsedTime(){order.push('e');return 1}});"
        "assert(order.join()==='e,n,p','name order: '+order.join());"
        "const get=Object.getOwnPropertyDescriptor(TransitionEvent.prototype,'propertyName').get;"
        "throws('TypeError',()=>get.call(new Event('x')));"
        "throws('TypeError',()=>get.call(new AnimationEvent('x')));"
        "throws('TypeError',()=>get.call({}));"
        "class Sub extends TransitionEvent{};const s=new Sub('x',{propertyName:'left'});"
        "assert(s instanceof Sub&&s.propertyName==='left','a subclass');",
        "transition names f02, f02b to f02h, g04, g05: TransitionEvent");
    p2b_script(&f,
        "assert(Object.keys(AnimationEvent.prototype).join()==='animationName,elapsedTime,pseudoElement',"
        "Object.keys(AnimationEvent.prototype).join());"
        "const a=new AnimationEvent('animationend',{animationName:'spin',elapsedTime:1.5,pseudoElement:'::before'});"
        "assert(Object.getOwnPropertyNames(a).join()==='isTrusted','own: '+Object.getOwnPropertyNames(a).join());"
        "assert(a.animationName==='spin'&&a.elapsedTime===1.5&&a.pseudoElement==='::before','members');"
        "const order=[];new AnimationEvent('x',{get pseudoElement(){order.push('p')},"
        "get animationName(){order.push('n')},get elapsedTime(){order.push('e');return 1}});"
        "assert(order.join()==='n,e,p','name order: '+order.join());"
        "const get=Object.getOwnPropertyDescriptor(AnimationEvent.prototype,'animationName').get;"
        "throws('TypeError',()=>get.call(new TransitionEvent('x')));",
        "transition names f03, g01: AnimationEvent's members are getters too");
    p2b_script(&f,
        "for(const n of ['TransitionEvent','transitionevent','TRANSITIONEVENT']){const e=document.createEvent(n);"
        "assert(e instanceof TransitionEvent&&e.type===''&&e.propertyName===''&&e.elapsedTime===0&&"
        "e.pseudoElement==='',n);}"
        "assert(!('initTransitionEvent' in document.createEvent('TransitionEvent')),'no initTransitionEvent');"
        "for(const n of ['AnimationEvent','WebKitAnimationEvent','WebKitTransitionEvent'])"
        "throws('NotSupportedError',()=>document.createEvent(n));",
        "transition names f04, g03: createEvent");
    fixture_free(&f);
}

/* The CSS animation events, made for a page that listens only by a legacy
 * name: start, iteration and end under their webkit names (n36), a legacy
 * once listener once (n38), a standard once listener heard at the first
 * iteration and the legacy one at the second (n16), and the event inside
 * a legacy listener an AnimationEvent (n29). */
static void tn_css(void)
{
    p2b_ms = 1000; p2b_us = 1000000;
    DomFixture f = tn_fixture(tn_html);
    if (!fixture_ready(&f)) return;
    wa_css_install(&f);
    const os64_html_node_t *box = wa_by_id(f.document->document, "box");
    p2b_script(&f,
        "globalThis.L=[];const box=document.getElementById('box');"
        "globalThis.rec=who=>e=>L.push(who+':'+e.type+':'+e.animationName+':'+e.elapsedTime+':'+"
        "(e instanceof AnimationEvent)+':'+e.isTrusted);"
        "for(const t of ['webkitAnimationStart','webkitAnimationIteration','webkitAnimationEnd'])"
        "box.addEventListener(t,rec('leg'));"
        "box.addEventListener('webkitAnimationIteration',rec('once'),{once:true});"
        "box.addEventListener('animationiteration',rec('std'),{once:true});",
        "transition names css: legacy listeners only");
    check(os64_dom_web_animations_next(f.binding) == 0, "transition names css: a legacy listener asks for a look");
    wa_step(&f, "transition names css: the first look");
    /* Four iterations: the standard once listener hears the first, and the
     * legacy name the second and third, so the legacy once listener has
     * two chances and takes one. */
    wa_css_add(1, box, "pulse", 1020, 100, 0, 4);
    p2b_advance(10);
    wa_step(&f, "transition names css: pulse seen before it starts");
    p2b_advance(20);
    wa_step(&f, "transition names css: started");
    p2b_advance(100);
    wa_step(&f, "transition names css: the first iteration");
    p2b_advance(100);
    wa_step(&f, "transition names css: the second");
    p2b_advance(100);
    wa_step(&f, "transition names css: the third");
    p2b_advance(100);
    wa_step(&f, "transition names css: ended");
    p2b_script(&f,
        "assert(L.join()==='leg:webkitAnimationStart:pulse:0:true:true,std:animationiteration:pulse:0.1:true:true,"
        "leg:webkitAnimationIteration:pulse:0.2:true:true,once:webkitAnimationIteration:pulse:0.2:true:true,"
        "leg:webkitAnimationIteration:pulse:0.3:true:true,leg:webkitAnimationEnd:pulse:0.4:true:true',L.join());",
        "transition names n16, n29, n36, n38: the CSS animation events by their legacy names");
    fixture_free(&f);
}

static void dom_transition_names_cases(void)
{
    tn_rows();
    tn_listens();
    tn_handlers();
    tn_interfaces();
    tn_css();
}
