/* SLICE 1b, THE WINDOW'S VIEW, THE SCROLL AND THE HISTORY (MODERN_WEB.md
 * § Slice 1b; dom.h § THE VIEW, GETCOMPUTEDSTYLE, HISTORY), on fake
 * providers, a case per sentence of the contract: the scroll and size
 * members, scrollingElement, the view's events, matchMedia and its lists,
 * getComputedStyle's declaration, the history's state updates, fragment
 * navigations and traversal events, and the inline style's split of a
 * shorthand; each name absent and nothing
 * dispatched with the switch off; and every binding allocation the new
 * operations make failed in turn. */

#include "garb/values.h"

#define VIEW_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}" \
    "function throws(n,f){let caught=false;try{f()}catch(e){caught=true;assert(e.name===n,'wanted '+n+' got '+e.name)}assert(caught,'no '+n);}"

typedef struct {
    os64_dom_view_t view;
    unsigned reads, scrolls;
    double asked_x, asked_y;
    bool refuse;
    unsigned currents;          // asked where it is scrolled to (scroll_current)
    bool owes;                  // a layout put off, which brings it back to y 100
} ViewFake;

static void fake_view_read(void *opaque, os64_dom_view_t *out)
{
    ViewFake *f = opaque;
    f->reads++;
    *out = f->view;
}

/* Clamped as a host clamps: to 0, and to 1000 by 2000. */
static bool fake_view_scroll(void *opaque, double x, double y, os64_dom_geometry_stats_t *cost)
{
    ViewFake *f = opaque;
    f->scrolls++;
    f->asked_x = x;
    f->asked_y = y;
    cost->layouts = 1;
    cost->elapsed_us = 7;
    if (f->refuse) return false;
    f->view.scroll_x = x < 0 ? 0 : x > 1000 ? 1000 : x;
    f->view.scroll_y = y < 0 ? 0 : y > 2000 ? 2000 : y;
    return true;
}

/* A layout put off is made, and the page is shorter with it. */
static void fake_view_scroll_current(void *opaque, os64_dom_geometry_stats_t *cost)
{
    ViewFake *f = opaque;
    f->currents++;
    if (!f->owes) return;
    f->owes = false;
    f->view.scroll_y = 100;
    cost->layouts = 1;
    cost->elapsed_us = 5;
}

typedef struct {
    unsigned calls;
    bool refuse, spill;
    const char *root_overflow, *body_overflow, *body_display, *root_display;
    /* The body's overflow-y apart from its overflow-x, and its four
     * margins, when set (a shorthand's serialization's cases). */
    const char *body_overflow_y, *body_margin[4];
    /* Any longhand's value on the body, when set (garb_prop_t's index). */
    const char *body_value[GARB_NPROPS];
    const os64_html_node_t *last;
    const os64_html_document_t *document;
} ComputedFake;

/* Every property `p<index>`, but those a case reads: `width` counts the
 * calls, so a held declaration is seen to ask again. */
static bool fake_computed(void *opaque, const os64_html_node_t *element, os64_dom_computed_t *out)
{
    ComputedFake *f = opaque;
    f->calls++;
    f->last = element;
    os64_dom_computed_cost(out, 1, 3);
    if (f->refuse) return false;
    if (element->parent == NULL) return true;           // detached: no style
    bool body = element->tag == OS64_HTML_TAG_BODY, root = element->tag == OS64_HTML_TAG_HTML;
    for (int32_t i = 0; i < GARB_NPROPS; i++) {
        char text[64];
        if (body && f->body_value[i]) snprintf(text, sizeof(text), "%s", f->body_value[i]);
        else if (i == GARB_WIDTH) snprintf(text, sizeof(text), "%upx", f->calls);
        else if (i == GARB_COLOR) snprintf(text, sizeof(text), "rgb(1, 2, 3)");
        else if (i == GARB_DISPLAY)
            snprintf(text, sizeof(text), "%s", body && f->body_display ? f->body_display
                                                : root && f->root_display ? f->root_display : "block");
        else if (i == GARB_OVERFLOW_Y && body && f->body_overflow_y)
            snprintf(text, sizeof(text), "%s", f->body_overflow_y);
        else if (i == GARB_OVERFLOW_X || i == GARB_OVERFLOW_Y)
            snprintf(text, sizeof(text), "%s", body && f->body_overflow ? f->body_overflow
                                                : root && f->root_overflow ? f->root_overflow : "visible");
        else if (body && i >= GARB_MARGIN_TOP && i < GARB_MARGIN_TOP + 4 && f->body_margin[i - GARB_MARGIN_TOP])
            snprintf(text, sizeof(text), "%s", f->body_margin[i - GARB_MARGIN_TOP]);
        else snprintf(text, sizeof(text), "p%d", (int)i);
        size_t length = strlen(text);
        if (f->spill && i == GARB_FLOAT) {
            static char big[1024 * 1024];
            memset(big, 'z', sizeof(big));
            if (!os64_dom_computed_put(out, i, big, sizeof(big))) return false;
            continue;
        }
        if (!os64_dom_computed_put(out, i, text, length)) return false;
    }
    return true;
}

typedef struct {
    char url[OS64_DOM_URL_MAX], state[OS64_DOM_STATE_MAX + 1], fragment[OS64_DOM_URL_MAX];
    bool has_state, push, replace, refuse;
    unsigned updates, fragments;
    uint32_t length;
} HistoryFake;

static bool fake_history_update(void *opaque, const char *url, const char *state, size_t length, bool push)
{
    HistoryFake *h = opaque;
    h->updates++;
    if (h->refuse) return false;
    snprintf(h->url, sizeof(h->url), "%s", url);
    h->has_state = state != NULL;
    memcpy(h->state, state != NULL ? state : "", state != NULL ? length : 0);
    h->state[state != NULL ? length : 0] = '\0';
    check(state == NULL || strlen(h->state) == length, "history: the state's length is its text's");
    h->push = push;
    if (push) h->length++;
    return true;
}

static bool fake_history_fragment(void *opaque, const char *url, bool replace)
{
    HistoryFake *h = opaque;
    h->fragments++;
    if (h->refuse) return false;
    snprintf(h->fragment, sizeof(h->fragment), "%s", url);
    h->replace = replace;
    if (!replace) h->length++;
    return true;
}

static uint32_t fake_history_length(void *opaque)
{
    return ((HistoryFake *)opaque)->length;
}

/* A fixture whose document has an address, for location and history. */
static DomFixture view_fixture(bool modern, const char *url)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = modern;
    options.url = url;
    return fixture_new(&options);
}

/* A step, held to os64_dom_view_owed: a host that steps only when that says
 * so misses no step that tells something (`ran` and not owed), and never
 * asks for ever (still owed after a step that told nothing). */
static bool step_as_owed(os64_dom_t *dom, os64_js_outcome_t *outcome, const char *what)
{
    bool owed = os64_dom_view_owed(dom);
    bool ran = os64_dom_view_step(dom, outcome);
    if (ran ? !owed : os64_dom_view_owed(dom)) fprintf(stderr, "%s: owed %d, ran %d\n", what, owed, ran);
    check(ran ? owed : !os64_dom_view_owed(dom), "view: a step is owed exactly while one has something to tell");
    return ran;
}

static bool view_step(DomFixture *f, const char *what)
{
    os64_js_outcome_t outcome;
    bool ran = step_as_owed(f->binding, &outcome, what);
    if (ran && outcome.status != OS64_JS_OK) fprintf(stderr, "%s: %s\n", what, outcome.message);
    check(!ran || outcome.status == OS64_JS_OK, what);
    return ran;
}

static void dom_view_scroll_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, VIEW_ASSERT
        "assert(scrollX===0&&scrollY===0&&pageXOffset===0&&pageYOffset===0,'no view reads zeros');"
        "assert(innerWidth===0&&innerHeight===0&&outerWidth===0&&outerHeight===0);"
        "assert(scrollTo(5,5)===undefined&&scrollY===0,'no view scrolls nowhere');",
        "view: without a provider");
    ViewFake v = {.view = {.width = 800, .height = 600, .outer_width = 820, .outer_height = 700,
                           .scroll_x = 3, .scroll_y = 40.5}};
    os64_dom_view_provider_t provider = {fake_view_read, fake_view_scroll, &v, NULL, false, NULL, NULL, NULL, NULL};
    os64_dom_set_view(f.binding, &provider);
    dom_script(&f, VIEW_ASSERT
        "assert(scrollX===3&&pageXOffset===3&&scrollY===40.5&&pageYOffset===40.5,'the scroll');"
        "assert(innerWidth===800&&innerHeight===600&&outerWidth===820&&outerHeight===700,'the sizes');"
        "scrollTo(10,20);assert(scrollX===10&&scrollY===20,'two numbers');"
        "scroll(11,21);assert(scrollX===11&&scrollY===21,'scroll is scrollTo');"
        "scrollTo({top:30});assert(scrollX===11&&scrollY===30,'a missing member keeps its axis');"
        "scrollTo({left:1,top:2,behavior:'smooth'});assert(scrollX===1&&scrollY===2,'smooth scrolls at once');"
        "scrollTo({left:4,behavior:'instant'});scrollTo({left:5,behavior:'auto'});assert(scrollX===5);"
        "scrollTo();scrollTo(undefined);scrollTo(null);scrollTo({});assert(scrollX===5&&scrollY===2,'nothing asked moves nothing');"
        "scrollBy(1,3);assert(scrollX===6&&scrollY===5,'scrollBy adds');"
        "scrollBy({top:10});assert(scrollX===6&&scrollY===15,'scrollBy one axis');"
        "scrollTo(NaN,Infinity);assert(scrollX===0&&scrollY===0,'non-finite is 0');"
        "assert(focus()===undefined&&blur()===undefined&&document.defaultView.focus===focus&&focus.name==='focus','window focus and blur do nothing');"
        "scrollTo(5000,-9);assert(scrollX===1000&&scrollY===0,'the host clamps');"
        "throws('TypeError',()=>scrollTo(5));throws('TypeError',()=>scrollBy(5));throws('TypeError',()=>scroll('x'));"
        "throws('TypeError',()=>scrollTo({behavior:''}));throws('TypeError',()=>scrollTo({left:1,behavior:'abcd'}));"
        "throws('TypeError',()=>scrollTo({behavior:200}));"
        "var order=[];scrollTo({get top(){order.push('top');return 1},get left(){order.push('left');return 1},"
        "get behavior(){order.push('behavior');return 'auto'}});assert(order.join()==='behavior,left,top','WebIDL member order');"
        "var bad={valueOf(){throw Error('valueOf')}};var r;try{scrollTo(bad,1)}catch(e){r=e.message}assert(r==='valueOf');"
        "innerWidth=5;assert(innerWidth===5&&Object.getOwnPropertyDescriptor(window,'innerWidth').value===5,'[Replaceable]');"
        "scrollY='mine';assert(scrollY==='mine');"
        "assert(scrollTo.name==='scrollTo'&&scroll.name==='scroll'&&scrollBy.name==='scrollBy','named as WebIDL names them');",
        "view: scroll and size");
    check(v.scrolls >= 10, "view: every scroll asks the host");
    os64_dom_geometry_stats_t before = os64_dom_geometry_stats(f.binding, true);
    dom_script(&f, "scrollTo(1,1);scrollBy(1,1);", "view: cost");
    os64_dom_geometry_stats_t cost = os64_dom_geometry_stats(f.binding, false);
    check(before.layouts > 0 && cost.layouts == 2 && cost.elapsed_us == 14,
          "view: what a scroll's layout cost is counted as geometry's");
    v.refuse = true;
    dom_script(&f, VIEW_ASSERT "throws('InvalidStateError',()=>scrollTo(1,1));", "view: a refused scroll");
    v.refuse = false;
    // A layout the host put off is made before the scroll position is read,
    // or counted from, and for no other member; its cost is the script's.
    static const struct { const char *source; unsigned layouts; } kCurrent[] = {
        {"assert(pageYOffset===100)", 1}, {"scrollX;assert(document.defaultView.pageYOffset===100)", 1},
        {"pageXOffset", 1}, {"scrollBy(0,5);assert(pageYOffset===105)", 2},
        {"scrollTo({left:1});assert(pageYOffset===100)", 2},
        {"document.documentElement.scrollBy(0,-5);assert(pageYOffset===95)", 2}};
    provider.scroll_current = fake_view_scroll_current;
    os64_dom_set_view(f.binding, &provider);
    dom_script(&f, "innerWidth;innerHeight;outerWidth;outerHeight;screenX;screenTop;matchMedia('(min-width:1px)').matches;",
               "view: the members that ask for no layout");
    check(v.currents == 0, "view: no other member asks for the scroll's layout");
    for (size_t i = 0; i < sizeof(kCurrent) / sizeof(kCurrent[0]); i++) {
        char code[512];
        snprintf(code, sizeof(code), VIEW_ASSERT "%s", kCurrent[i].source);
        v.view.scroll_y = 900;
        v.owes = true;
        v.currents = 0;
        (void)os64_dom_geometry_stats(f.binding, true);
        dom_script(&f, code, "view: a layout put off");
        cost = os64_dom_geometry_stats(f.binding, false);
        check(v.currents > 0 && !v.owes && cost.layouts == kCurrent[i].layouts,
              "view: a layout put off is made for the scroll position, and counted");
    }
    provider.scroll_current = NULL;
    os64_dom_set_view(f.binding, &provider);
    // A scroll whose layout runs out the task's time stops the script, as
    // a geometry read does.
    dom_clock_step = 600000;
    os64_js_outcome_t outcome;
    const char *source = "for(;;){try{scrollTo(1,1)}catch(e){}}";
    check(os64_js_run(f.runtime, source, strlen(source), "view-overrun", &outcome) == OS64_JS_LIMIT,
          "view: a scroll past the budget is a sticky limit");
    dom_clock_step = 0;
    fixture_free(&f);
}

static void dom_view_scrolling_element_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, VIEW_ASSERT
        "assert(document.scrollingElement===document.documentElement,'standards: the root');"
        "var d=Object.getOwnPropertyDescriptor(Document.prototype,'scrollingElement');"
        "assert(d&&d.get&&!d.set,'read-only');throws('TypeError',()=>d.get.call(document.body));",
        "scrollingElement: standards mode");
    fixture_free(&f);

    // A quirks document: the body, unless it and the root both scroll.
    DomFixture q = {0};
    os64_html_options_t html_options = os64_html_options_default();
    html_options.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&html_options);
    static const char quirks[] = "<html><body><p>quirks</p></body></html>";
    os64_html_parser_feed(parser, quirks, sizeof(quirks) - 1);
    q.document = os64_html_parser_finish(parser);
    q.state = os64_page_state_create(q.document, 0);
    os64_js_config_t config = fixture_config();
    q.runtime = create_fixture(&config);
    os64_js_outcome_t outcome;
    q.binding = os64_dom_create(q.runtime, q.document, q.state, NULL, &outcome);
    if (!fixture_ready(&q)) return;
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===document.body,'quirks: the body, with no style to ask');",
               "scrollingElement: quirks without a provider");
    ComputedFake c = {.document = q.document};
    os64_dom_set_computed(q.binding, fake_computed, &c);
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===document.body);", "scrollingElement: nothing scrolls");
    c.root_overflow = "clip";
    c.body_overflow = "auto";
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===null,'a clip root counts as hidden');",
               "scrollingElement: both scroll");
    c.body_overflow = "clip";
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===document.body,'a clip body does not');",
               "scrollingElement: the body clips");
    c.root_overflow = "visible";
    c.body_overflow = "scroll";
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===document.body,'the root does not scroll');",
               "scrollingElement: only the body");
    c.root_overflow = "scroll";
    c.body_display = "none";
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===document.body,'a body with no box');",
               "scrollingElement: an undisplayed body");
    c.body_display = "contents";
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===document.body,'a contents body has no box');",
               "scrollingElement: a contents body");
    c.body_display = NULL;
    c.body_overflow = "auto";
    c.root_display = "none";
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===document.body,'a root with no box: nor has the body');",
               "scrollingElement: an undisplayed root");
    c.root_display = "contents";
    dom_script(&q, VIEW_ASSERT "assert(document.scrollingElement===null,'a contents root leaves the body its box');",
               "scrollingElement: a contents root");
    c.root_display = NULL;
    dom_script(&q, VIEW_ASSERT "document.documentElement.removeChild(document.body);"
               "assert(document.scrollingElement===null,'no body');", "scrollingElement: no body");
    fixture_free(&q);
}

static void dom_view_event_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    os64_js_outcome_t outcome;
    check(!os64_dom_view_step(f.binding, &outcome), "view step: nothing owed without a view");
    ViewFake v = {.view = {.width = 800, .height = 600}};
    os64_dom_view_provider_t provider = {fake_view_read, fake_view_scroll, &v, NULL, false, NULL, NULL, NULL, NULL};
    os64_dom_set_view(f.binding, &provider);
    check(!view_step(&f, "view step: unmoved"), "view step: a view that has not moved owes nothing");
    v.view.scroll_y = 10;
    check(!view_step(&f, "view step: scroll heard by nothing"), "view step: a scroll nothing hears costs no task");
    dom_script(&f, "var heard=[];"
        "addEventListener('resize',e=>heard.push('resize:'+e.bubbles+':'+(e.target===window)+':'+e.isTrusted));"
        "document.addEventListener('scroll',e=>heard.push('doc:'+e.bubbles+':'+(e.target===document)));"
        "addEventListener('scroll',e=>heard.push('win:'+(e.currentTarget===window)));"
        "onscroll=e=>heard.push('onscroll');", "view step: listeners");
    v.view.width = 640;
    v.view.scroll_y = 20;
    check(view_step(&f, "view step: resize"), "view step: a resize runs");
    check(view_step(&f, "view step: scroll"), "view step: then the scroll");
    check(!view_step(&f, "view step: done"), "view step: then nothing");
    dom_script(&f, VIEW_ASSERT
        "assert(heard.join()==='resize:false:true:true,doc:true:true,win:true,onscroll','resize at window, scroll at the document bubbling to window: '+heard.join());",
        "view step: what was heard");
    // matchMedia and the lists' change events.
    dom_script(&f, VIEW_ASSERT
        "assert(typeof matchMedia==='function');"
        "var wide=matchMedia('(min-width: 700px)'),narrow=matchMedia('(max-width:700PX)');"
        "assert(wide instanceof MediaQueryList&&!wide.matches&&narrow.matches,'judged at the view now');"
        "assert(wide.media==='(min-width: 700px)'&&narrow.media==='(max-width: 700px)','serialised');"
        "assert(matchMedia('').media===''&&matchMedia('').matches,'an empty list');"
        "assert(matchMedia('::').media==='not all'&&!matchMedia('::').matches,'not a query');"
        "assert(matchMedia('all and (min-width:1px)').media==='(min-width: 1px)');"
        "throws('TypeError',()=>matchMedia());throws('TypeError',()=>new MediaQueryList());"
        "assert(Object.prototype.toString.call(wide)==='[object MediaQueryList]');"
        "var changes=[];wide.addEventListener('change',e=>changes.push('wide:'+e.matches+':'+e.media+':'+(e instanceof MediaQueryListEvent)+':'+(e.target===wide)+':'+e.bubbles+e.cancelable));"
        "narrow.onchange=e=>changes.push('narrow:'+e.matches);"
        "var gone=matchMedia('(min-width: 700px)');gone.addListener(e=>changes.push('gone'));"
        "var cb=e=>changes.push('removed');gone.addListener(cb);gone.removeListener(cb);gone.addListener(null);"
        "var silent=matchMedia('(min-width: 700px)');"
        "var dark=matchMedia('(prefers-color-scheme: dark)');dark.addEventListener('change',e=>changes.push('dark:'+e.matches));",
        "matchMedia: lists");
    v.view.width = 900;
    check(view_step(&f, "media: the resize"), "media: the resize comes before the lists");
    check(view_step(&f, "media: first"), "media: the first list that changed");
    check(view_step(&f, "media: second"), "media: the second, a call later");
    check(view_step(&f, "media: third"), "media: the third");
    check(!view_step(&f, "media: done"), "media: a list nothing hears owes no task");
    dom_script(&f, VIEW_ASSERT
        "assert(changes.join()==='wide:true:(min-width: 700px):true:true:falsefalse,narrow:false,gone','in the order made: '+changes.join());"
        "assert(wide.matches&&!narrow.matches&&silent.matches);changes.length=0;",
        "media: what was heard");
    v.view.width = 500;
    v.view.width = 900;
    check(!view_step(&f, "media: undone"), "media: a change undone before a step owes nothing");
    v.view.dark = true;
    check(view_step(&f, "media: dark"), "media: the person's scheme");
    check(!view_step(&f, "media: dark done"), "media: and nothing after");
    dom_script(&f, VIEW_ASSERT "assert(changes.join()==='dark:true'&&dark.matches,changes.join());"
        "var e=new MediaQueryListEvent('test');assert(e.type==='test'&&e.media===''&&e.matches===false&&!e.bubbles&&!e.cancelable);"
        "e=new MediaQueryListEvent('change',{media:'x',matches:1,bubbles:true,cancelable:true});"
        "assert(e.media==='x'&&e.matches===true&&e.bubbles&&e.cancelable&&e instanceof Event);"
        "throws('TypeError',()=>MediaQueryListEvent('change'));"
        "assert(Object.getPrototypeOf(MediaQueryListEvent)===Event);"
        "var n=0;wide.dispatchEvent(new Event('change'));wide.onchange=()=>n++;wide.dispatchEvent(new Event('change'));"
        "assert(n===1,'a script dispatches at a list');wide.onchange=null;"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(MediaQueryList.prototype,'media').get.call({}));",
        "media: events and the constructor");
    // A list nobody keeps is collected and its record freed at the next
    // matchMedia; one a listener holds is kept.
    size_t base = os64_dom_bytes(f.binding);
    dom_script(&f, "for(var i=0;i<200;i++)matchMedia('(min-width: '+i+'px)');", "media: lists dropped");
    size_t grown = os64_dom_bytes(f.binding);
    dom_script(&f, "matchMedia('(color)');", "media: one more");
    size_t swept = os64_dom_bytes(f.binding);
    check(grown < base + 512 && swept < base + 512,
          "media: a list nobody keeps is freed by the next matchMedia, so dropped lists cost nothing");
    dom_script(&f, "changes.length=0;", "media: forget");
    v.view.width = 100;
    check(view_step(&f, "media: held resize"), "media: the resize");
    check(view_step(&f, "media: held"), "media: a list a listener holds still hears its change");
    dom_script(&f, VIEW_ASSERT "assert(changes[0]==='wide:false:(min-width: 700px):true:true:falsefalse',changes.join());",
               "media: held, heard");
    // A list is held only while something listens on it (the fourth cold
    // read): an add then a remove, a read of onchange, a remove from a list
    // nothing was added to, a handler set and cleared, and a dispatch at a
    // list nothing hears each leave the binding where it was once the lists
    // are dropped and the next step sweeps; and the list a listener still
    // holds keeps hearing.
    for (int i = 0; i < 8 && view_step(&f, "media: settle"); i++) {}
    dom_script(&f, "changes.length=0;", "media: forget what settling heard");
    size_t entries = os64_dom_registry_count(f.binding);
    dom_script(&f, VIEW_ASSERT "var kept=matchMedia('(color)');assert(kept.onchange===null);"
        "kept.removeEventListener('change',()=>0);kept.onchange=null;", "media: a read and a remove");
    check(os64_dom_registry_count(f.binding) == entries,
          "media: reading onchange, removing a listener and clearing the handler make no entry");
    dom_script(&f, "kept=null;", "media: drop it");
    size_t before = os64_dom_bytes(f.binding), held = os64_dom_registry_count(f.binding);
    dom_script(&f, VIEW_ASSERT "var h=()=>0;"
        "for(var i=0;i<200;i++){var m=matchMedia('(min-width: '+i+'px)');m.addEventListener('change',h);"
        "m.removeEventListener('change',h);}"
        "for(var i=0;i<50;i++){var r=matchMedia('(color)');assert(r.onchange===null);r.removeEventListener('change',h);"
        "r.onchange=null;}"
        "for(var i=0;i<50;i++){var s=matchMedia('(color)');s.onchange=h;s.onchange=null;s.dispatchEvent(new Event('change'));}"
        "m=r=s=null;", "media: lists listened to and let go");
    check(!view_step(&f, "media: swept"), "media: the step that sweeps owes nothing");
    size_t after = os64_dom_bytes(f.binding);
    if (after > before + 512 || os64_dom_registry_count(f.binding) != held)
        fprintf(stderr, "media release: %zu bytes before, %zu after; registry %zu before, %zu after\n", before, after,
                held, os64_dom_registry_count(f.binding));
    check(after <= before + 512 && os64_dom_registry_count(f.binding) == held,
          "media: a list nothing listens on any more is let go and swept, whatever was done to it");
    dom_script(&f, "changes.length=0;", "media: forget again");
    v.view.width = 900;
    check(view_step(&f, "media: held again resize"), "media: the resize back");
    check(view_step(&f, "media: held again"), "media: the held list still hears");
    dom_script(&f, VIEW_ASSERT "assert(changes[0]==='wide:true:(min-width: 700px):true:true:falsefalse',changes.join());",
               "media: held, heard again");
    fixture_free(&f);
}

static void dom_view_computed_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, VIEW_ASSERT
        "var cs=getComputedStyle(document.body);throws('InvalidStateError',()=>cs.color);"
        "assert(getComputedStyle(document.body,'::before').color==='','a pseudo-element answers empty with no provider');",
        "computed: without a provider");
    ComputedFake c = {.document = f.document};
    os64_dom_set_computed(f.binding, fake_computed, &c);
    dom_script(&f, VIEW_ASSERT
        "var b=document.body,cs=getComputedStyle(b);assert(document.defaultView===window);"
        "assert(typeof CSSStyleDeclaration==='function'&&cs instanceof CSSStyleDeclaration&&b.style instanceof CSSStyleDeclaration,"
        "'one interface, both declarations');throws('TypeError',()=>new CSSStyleDeclaration());"
        "assert(Object.prototype.toString.call(cs)==='[object CSSStyleDeclaration]'&&CSSStyleDeclaration.prototype.constructor===CSSStyleDeclaration);"
        "assert(Object.getPrototypeOf(cs)===CSSStyleDeclaration.prototype&&cs.setProperty===b.style.setProperty,'one prototype');"
        "var own=Object.getOwnPropertyDescriptor(cs,'color');"
        "assert(own&&own.value==='rgb(1, 2, 3)'&&own.writable&&own.enumerable&&own.configurable&&!own.get,'a name is own data');"
        "throws('TypeError',()=>Object.getOwnPropertyDescriptor(Document.prototype,'defaultView').get.call(b));"
        "assert(cs.color==='rgb(1, 2, 3)'&&cs.getPropertyValue('COLOR')==='rgb(1, 2, 3)','camel case, any case');"
        "assert(cs.backgroundColor===cs['background-color']&&cs.backgroundColor==='p2','dashed attributes');"
        "assert(cs.WebkitTextFillColor===cs.webkitTextFillColor&&cs['-webkit-text-fill-color']===cs.webkitTextFillColor,'webkit-cased');"
        "assert(cs.cssFloat===cs.float&&cs.cssFloat===cs.getPropertyValue('float'));"
        "assert(cs.getPropertyValue('--custom')===''&&cs.getPropertyValue('nonsense')===''&&cs.getPropertyPriority('color')==='');"
        "var a=cs.width,z=cs.width;assert(a!==z,'every read asks again: live');"
        "assert(cs.cssText===''&&cs.parentRule===null);"
        "assert(cs.length>100&&cs.item(0)===cs[0]&&cs.item(cs.length)===''&&cs[cs.length]===undefined);"
        "var names=[...cs];assert(names.length===cs.length&&names.indexOf('color')>=0);"
        "var sorted=names.slice().sort((x,y)=>(x[0]==='-')!==(y[0]==='-')?(x[0]==='-'?1:-1):(x<y?-1:1));"
        "assert(names.join()===sorted.join(),'lexicographic, prefixed names last');"
        "assert(names[names.length-1]==='-webkit-text-fill-color');"
        "throws('NoModificationAllowedError',()=>cs.setProperty('color','red'));"
        "throws('NoModificationAllowedError',()=>cs.removeProperty('color'));"
        "throws('NoModificationAllowedError',()=>{cs.color='red'});"
        "throws('NoModificationAllowedError',()=>{cs.cssText='color:red'});"
        "assert(getComputedStyle(b)!==cs,'a new declaration each call');"
        "var p=getComputedStyle(b,'::after');assert(p.color===''&&p.length===0,'a pseudo-element answers empty');"
        "assert(getComputedStyle(b,'after').color==='rgb(1, 2, 3)','no colon: the element');"
        "assert(getComputedStyle(b,null).color==='rgb(1, 2, 3)'&&getComputedStyle(b,'').color==='rgb(1, 2, 3)');"
        "throws('TypeError',()=>getComputedStyle());throws('TypeError',()=>getComputedStyle(document));"
        "throws('TypeError',()=>getComputedStyle({}));throws('TypeError',()=>getComputedStyle(document.createTextNode('t')));"
        "var fl=Object.getOwnPropertyDescriptor(CSSStyleDeclaration.prototype,'cssFloat');"
        "assert(fl.get.call(cs)===cs.getPropertyValue('float')&&fl.get.call(b.style)==='','cssFloat answers for either');"
        "throws('TypeError',()=>fl.get.call({}));"
        "var loose=document.createElement('div'),lcs=getComputedStyle(loose);"
        "assert(lcs.color===''&&lcs.length===0&&lcs.item(0)===''&&[...lcs].length===0,'a detached element has no style');"
        "document.body.appendChild(loose);assert(lcs.color==='rgb(1, 2, 3)'&&lcs.length>0,'connected, it has');"
        "loose.remove();assert(lcs.length===0);",
        "computed: the declaration");
    /* Shorthands, aliases and flow-relative names: answered from the
     * longhands, never through the inline style's member (which threw
     * "Expected an inline style object" at a page's `.overflow`). */
    dom_script(&f, VIEW_ASSERT
        "var b=document.body,cs=getComputedStyle(b),bad=[];"
        "for(var k of Object.getOwnPropertyNames(b.style)){"
        "try{var v=cs[k];if(typeof v!=='string')bad.push(k+':'+typeof v)}"
        "catch(e){bad.push(k+':'+e.name+':'+e.message)}}"
        "assert(bad.length===0,'every name a style answers, a computed declaration answers: '+bad.slice(0,5).join('|'));"
        "assert(cs.overflow==='visible'&&cs.getPropertyValue('overflow')==='visible'&&cs.getPropertyValue('OVERFLOW')==='visible',"
        "'every longhand the same: that value');"
        "assert(cs.margin===[cs.marginTop,cs.marginRight,cs.marginBottom,cs.marginLeft].join(' '),'four sides: '+cs.margin);"
        "assert(cs.gap===cs.rowGap+' '+cs.columnGap,'a pair: '+cs.gap);"
        "assert(cs.font===''&&cs.background===''&&cs.border==='','what one value cannot say answers empty');"
        "assert(cs.gridRow==='','a grid line pair answers empty, not a pair without its slash: '+cs.gridRow);"
        "throws('NoModificationAllowedError',()=>{cs.overflow='hidden'});"
        "throws('NoModificationAllowedError',()=>{cs['margin-inline-start']='1px'});"
        "var loose=document.createElement('div');assert(getComputedStyle(loose).overflow==='','detached: empty');",
        "computed: shorthands");
    c.body_overflow = "hidden";
    c.body_overflow_y = "auto";
    dom_script(&f, VIEW_ASSERT "var cs=getComputedStyle(document.body);"
        "assert(cs.overflow==='hidden auto','a pair that differs, in its order: '+cs.overflow);",
        "computed: overflow's pair");
    c.body_overflow = NULL;
    c.body_overflow_y = NULL;
    c.body_margin[0] = "1px"; c.body_margin[1] = "2px"; c.body_margin[2] = "1px"; c.body_margin[3] = "2px";
    dom_script(&f, VIEW_ASSERT "assert(getComputedStyle(document.body).margin==='1px 2px',getComputedStyle(document.body).margin);",
               "computed: a box's two values");
    c.body_margin[2] = "3px";
    dom_script(&f, VIEW_ASSERT "assert(getComputedStyle(document.body).margin==='1px 2px 3px',getComputedStyle(document.body).margin);",
               "computed: a box's three values");
    c.body_margin[0] = c.body_margin[1] = c.body_margin[2] = c.body_margin[3] = "4px";
    dom_script(&f, VIEW_ASSERT "assert(getComputedStyle(document.body).margin==='4px');", "computed: a box's one value");
    for (int i = 0; i < 4; i++) c.body_margin[i] = NULL;
    /* A side's value with a space in it (a colour) still makes a box; a
     * corner's pair does not. */
    const char *colours[4] = {"rgb(255, 0, 0)", "rgb(0, 128, 0)", "rgb(0, 0, 255)", "rgb(0, 0, 0)"};
    for (int i = 0; i < 4; i++) c.body_value[GARB_BORDER_TOP_COLOR + i] = colours[i];
    c.body_value[GARB_BORDER_TOP_LEFT_RADIUS] = "10px 5px";
    c.body_value[GARB_ROW_GAP] = "8px";
    c.body_value[GARB_COLUMN_GAP] = "16px";
    c.body_value[GARB_BACKGROUND_POSITION_X] = "0%";
    c.body_value[GARB_BACKGROUND_POSITION_Y] = "0%";
    c.body_value[GARB_GRID_ROW_START] = c.body_value[GARB_GRID_ROW_END] = "span 2";
    dom_script(&f, VIEW_ASSERT "var cs=getComputedStyle(document.body);"
        "assert(cs.borderColor==='rgb(255, 0, 0) rgb(0, 128, 0) rgb(0, 0, 255) rgb(0, 0, 0)','colours: '+cs.borderColor);"
        "assert(cs.borderRadius==='','an elliptical corner: '+cs.borderRadius);"
        "assert(cs.gap==='8px 16px'&&cs.gridGap==='8px 16px'&&cs.getPropertyValue('grid-gap')==='8px 16px',"
        "'grid-gap is gap: '+cs.gridGap);"
        "assert(cs.backgroundPosition==='0% 0%','a position is never one value: '+cs.backgroundPosition);"
        "assert(cs.gridRow==='','grid lines that are not all auto answer empty, not one of them: '+cs.gridRow);",
        "computed: colours, corners, grid-gap, a position and grid lines");
    c.body_value[GARB_BACKGROUND_POSITION_X] = "0%, 50%";
    c.body_value[GARB_BACKGROUND_POSITION_Y] = "0%, 100%";
    c.body_value[GARB_GRID_ROW_START] = c.body_value[GARB_GRID_ROW_END] = "auto";
    dom_script(&f, VIEW_ASSERT "var cs=getComputedStyle(document.body);"
        "assert(cs.backgroundPosition==='0% 0%, 50% 100%','a layer at a time: '+cs.backgroundPosition);"
        "assert(cs.gridRow==='auto',cs.gridRow);",
        "computed: a position's layers, and grid lines all auto");
    c.body_value[GARB_BACKGROUND_POSITION_Y] = "0%";
    dom_script(&f, VIEW_ASSERT "assert(getComputedStyle(document.body).backgroundPosition==='','layers that do not pair');",
               "computed: a position's layers that do not pair");
    for (int i = 0; i < 4; i++) c.body_value[GARB_BORDER_TOP_LEFT_RADIUS + i] = "10px 5px";
    dom_script(&f, VIEW_ASSERT "var cs=getComputedStyle(document.body);"
        "assert(cs.borderRadius==='','four equal ellipses are not one value: '+cs.borderRadius);",
        "computed: four equal elliptical corners");
    // The supported caps and ligature pairs, as serialized by Chrome 159.
    // A nonempty shorthand must reconstruct both longhands when copied.
    static const struct { const char *caps, *ligatures, *want; } kVariant[] = {
        {"normal", "normal", "normal"},
        {"normal", "none", "none"},
        {"normal", "common-ligatures", "common-ligatures"},
        {"normal", "no-common-ligatures", "no-common-ligatures"},
        {"small-caps", "normal", "small-caps"},
        {"small-caps", "none", ""},
        {"small-caps", "common-ligatures", "common-ligatures small-caps"},
        {"small-caps", "no-common-ligatures", "no-common-ligatures small-caps"},
    };
    for (size_t i = 0; i < sizeof(kVariant) / sizeof(kVariant[0]); i++) {
        c.body_value[GARB_FONT_VARIANT_CAPS] = kVariant[i].caps;
        c.body_value[GARB_FONT_VARIANT_LIGATURES] = kVariant[i].ligatures;
        char script[768];
        snprintf(script, sizeof(script), VIEW_ASSERT
                 "var cs=getComputedStyle(document.body),v=cs.fontVariant;"
                 "assert(v==='%s'&&cs.getPropertyValue('font-variant')===v,'font-variant: '+v);"
                 "if(v){var copy=document.createElement('span').style;copy.fontVariant=v;"
                 "assert(copy.fontVariantCaps==='%s'&&copy.fontVariantLigatures==='%s','copy: '+v)}",
                 kVariant[i].want, kVariant[i].caps, kVariant[i].ligatures);
        dom_script(&f, script, "computed: font-variant round trip");
    }
    /* `transition` an item at a time, as Chrome 159 writes it
     * (TRANSITIONS.md § 9): the initial parts left out, the duration kept
     * where a delay is written, `all` kept only when nothing else is. */
    static const struct { const char *in[5], *want; } kTransition[] = {
        {{"opacity", "0.08s", "ease", "0s", "normal"}, "opacity 0.08s"},
        {{"all", "0s", "ease", "0s", "normal"}, "all"},
        {{"all", "0s", "ease-in", "0s", "normal"}, "ease-in"},
        {{"all", "0s", "ease", "1s", "normal"}, "0s 1s"},
        {{"all", "0s", "ease", "0s", "allow-discrete"}, "allow-discrete"},
        {{"none", "1s", "ease", "0s", "normal"}, "none 1s"},
        {{"opacity", "1s", "ease-in", "2s", "allow-discrete"}, "opacity 1s ease-in 2s allow-discrete"},
        {{"a", "1s, 2s", "ease", "0s", "normal"}, "a 1s"},
        {{"a, b", "0s", "linear, ease-in, ease-out", "0s", "normal"}, "a linear, b ease-in"},
        {{"opacity, color, width", "1s, 2s", "ease", "0s", "normal"}, "opacity 1s, color 2s, width 1s"},
        {{"opacity, color", "1s, 2s", "steps(4), cubic-bezier(0.1, 0.2, 0.3, 0.4)", "0s, 0s", "normal, normal"},
         "opacity 1s steps(4), color 2s cubic-bezier(0.1, 0.2, 0.3, 0.4)"},
        {{"border, margin, all", "1s, 2s, 3s", "ease, ease, ease", "0s, 0s, 0s", "normal, normal, normal"},
         "border 1s, margin 2s, 3s"},
        {{"opacity", "0s", "ease", "-1s", "normal"}, "opacity 0s -1s"},
    };
    for (size_t i = 0; i < sizeof(kTransition) / sizeof(kTransition[0]); i++) {
        for (int k = 0; k < 5; k++) c.body_value[GARB_TRANSITION_PROPERTY + k] = kTransition[i].in[k];
        char script[512];
        snprintf(script, sizeof(script), VIEW_ASSERT "var cs=getComputedStyle(document.body);"
                 "assert(cs.transition==='%s'&&cs.getPropertyValue('transition')===cs.transition&&"
                 "cs.webkitTransition===cs.transition,'transition: '+cs.transition);", kTransition[i].want);
        dom_script(&f, script, "computed: the transition shorthand");
    }
    memset(c.body_value, 0, sizeof(c.body_value));
    check(c.last != NULL && c.last->kind == OS64_HTML_ELEMENT, "computed: the provider is asked for the element");
    os64_dom_geometry_stats(f.binding, true);
    unsigned calls = c.calls;
    dom_script(&f, "getComputedStyle(document.body).color;getComputedStyle(document.body).display;", "computed: cost");
    check(c.calls == calls + 2 && os64_dom_geometry_stats(f.binding, false).layouts == 2,
          "computed: each read's style costs what the provider said");
    c.refuse = true;
    dom_script(&f, VIEW_ASSERT "throws('InvalidStateError',()=>getComputedStyle(document.body).color);", "computed: refused");
    c.refuse = false;
    size_t base = os64_dom_bytes(f.binding);
    dom_script(&f, "for(var i=0;i<500;i++)getComputedStyle(document.body).color;", "computed: in a loop");
    check(os64_dom_bytes(f.binding) == base, "computed: a declaration is engine memory, the snapshot one buffer");
    fixture_free(&f);
    // A snapshot past the binding's budget is refused whole.
    os64_dom_options_t small = os64_dom_default_options();
    small.max_bytes = 512 * 1024;
    DomFixture tight = fixture_new(&small);
    if (fixture_ready(&tight)) {
        ComputedFake spill = {.spill = true, .document = tight.document};
        os64_dom_set_computed(tight.binding, fake_computed, &spill);
        size_t before = os64_dom_bytes(tight.binding);
        for (int i = 0; i < 4; i++)
            dom_script(&tight, VIEW_ASSERT "throws('QuotaExceededError',()=>getComputedStyle(document.body).float);",
                       "computed: a snapshot past the budget");
        spill.spill = false;
        dom_script(&tight, VIEW_ASSERT "assert(getComputedStyle(document.body).color==='rgb(1, 2, 3)');",
                   "computed: a snapshot that fits, after one that did not");
        check(os64_dom_bytes(tight.binding) <= before + 64 * 1024,
              "computed: a refused snapshot keeps nothing it grew for");
        fixture_free(&tight);
    }
}

static void dom_view_history_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/dir/page.html?q=1#start");
    if (!fixture_ready(&f)) return;
    dom_script(&f, VIEW_ASSERT
        "assert(history.state===null&&history.length===1&&history.scrollRestoration==='auto');"
        "history.pushState({a:1,b:[1,'two',null,true],c:{d:undefined,e:'\\u2603'}},'');"
        "var s=history.state;assert(s.a===1&&s.b[1]==='two'&&s.b[2]===null&&s.c.e==='\\u2603'&&!('d' in s.c),'JSON carries it');"
        "assert(history.state===s,'the same object each read');"
        "var mine={x:1};history.replaceState(mine,'');assert(history.state!==mine&&history.state.x===1,'a fresh copy');"
        "assert(location.href==='http://view.test/dir/page.html?q=1#start','no address: the same one');"
        "history.pushState(null,'','other.html#frag');assert(location.href==='http://view.test/dir/other.html#frag'&&history.state===null);"
        /* a base without href is the document's URL, resolved from "": no
         * fragment (0f's P6a) */
        "assert(document.createElement('base').href==='http://view.test/dir/other.html');"
        "history.pushState(2,'','?x=1');assert(location.search==='?x=1'&&location.pathname==='/dir/other.html'&&history.state===2);"
        "history.pushState(undefined,'');assert(history.state===null,'undefined is null');"
        "history.pushState([undefined],'');assert(history.state[0]===null,'in an array undefined is null');"
        "assert(location.href==='http://view.test/dir/other.html?x=1','no address: unchanged');"
        "history.pushState(3,'','#keep');history.pushState(4,'','');assert(location.hash==='#keep'&&history.state===4,'an empty address is none');",
        "history: state updates");
    dom_script(&f, VIEW_ASSERT
        "throws('SecurityError',()=>history.pushState(1,'','http://elsewhere.test/'));"
        "throws('SecurityError',()=>history.pushState(1,'','https://view.test/'));"
        "throws('SecurityError',()=>history.replaceState(1,'','http://view.test:8080/'));"
        "throws('SecurityError',()=>history.pushState(1,'','javascript:1'));"
        "throws('DataCloneError',()=>history.pushState(()=>1,''));"
        "throws('DataCloneError',()=>history.pushState({f(){}},''));"
        "throws('DataCloneError',()=>history.pushState(Symbol('s'),''));"
        "throws('DataCloneError',()=>history.pushState(1n,''));"
        "throws('DataCloneError',()=>history.pushState(NaN,''));"
        "throws('DataCloneError',()=>history.pushState({n:-Infinity},''));"
        "throws('DataCloneError',()=>history.pushState(-0,''));"
        "throws('DataCloneError',()=>history.pushState(new Date(0),''));"
        "throws('DataCloneError',()=>history.pushState(new Map(),''));"
        "throws('DataCloneError',()=>history.pushState(document.body,''));"
        "throws('DataCloneError',()=>history.pushState([1,,3],''));"
        "var named=[1];named.x=2;throws('DataCloneError',()=>history.pushState(named,''));"
        "var loop={};loop.self=loop;throws('DataCloneError',()=>history.pushState(loop,''));"
        "var deep={};for(var i=0,at=deep;i<100;i++)at=at.n={};throws('DataCloneError',()=>history.pushState(deep,''));"
        "throws('QuotaExceededError',()=>history.pushState('x'.repeat(2*1024*1024),''));"
        "throws('TypeError',()=>history.pushState(1));"
        "throws('TypeError',()=>history.pushState(1,Symbol('t')));"
        "var shared={k:1};history.pushState({a:shared,b:shared},'');assert(history.state.a.k===1&&history.state.b.k===1);"
        "var gets=0;history.pushState({get g(){gets++;return 5}},'');assert(gets===1&&history.state.g===5,'a getter runs once');"
        "var refused;try{history.pushState(()=>1,'','http://elsewhere.test/')}catch(e){refused=e.name}"
        "assert(refused==='DataCloneError','the state is judged before the address');"
        "assert(history.state.g===5,'a refusal changes nothing');"
        "history.scrollRestoration='manual';assert(history.scrollRestoration==='manual');"
        "history.scrollRestoration='nonsense';assert(history.scrollRestoration==='manual');"
        "history.scrollRestoration='auto';assert(history.scrollRestoration==='auto');history.scrollRestoration='manual';",
        "history: refusals");
    check(os64_dom_history_manual(f.binding), "history: the page's scroll restoration reaches the host");
    HistoryFake h = {.length = 4};
    os64_dom_history_t host = {fake_history_update, fake_history_fragment, fake_history_length, &h};
    os64_dom_set_history(f.binding, &host);
    dom_script(&f, VIEW_ASSERT
        "assert(history.length===4,'the host counts the entries');"
        "history.pushState({k:'v'},'','/next');assert(history.length===5&&location.pathname==='/next');",
        "history: through the host");
    check(h.updates == 1 && h.push && strcmp(h.url, "http://view.test/next") == 0 && h.has_state &&
          strcmp(h.state, "{\"k\":\"v\"}") == 0, "history: the host hears the entry, its address and its JSON");
    dom_script(&f, "history.replaceState(null,'');", "history: replace through the host");
    check(h.updates == 2 && !h.push && !h.has_state, "history: replace, and a null state is no state");
    h.refuse = true;
    dom_script(&f, VIEW_ASSERT
        "throws('QuotaExceededError',()=>history.pushState(9,'','/refused'));"
        "assert(location.pathname==='/next'&&history.state===null,'the host refused: nothing changed');",
        "history: the host refuses");
    h.refuse = false;
    // A fragment navigation is the host's, at once.
    unsigned fragments = h.fragments;
    dom_script(&f, VIEW_ASSERT
        "location.hash='part';assert(location.hash==='#part'&&location.href==='http://view.test/next#part','at once');"
        "assert(history.state===null);location.hash='#part';location.hash='part';location.href=location.href;",
        "history: location.hash");
    check(h.fragments == fragments + 2 && h.replace && strcmp(h.fragment, "http://view.test/next#part") == 0,
          "history: the host takes each, the hash it has already no navigation, the same address replacing");
    os64_dom_navigation_t ask;
    check(!os64_dom_take_navigation(f.binding, &ask), "history: a fragment the host took is no ask");
    dom_script(&f, "location.href='#two';location.replace('#three');", "history: href and replace");
    check(h.fragments == fragments + 4 && h.replace && strcmp(h.fragment, "http://view.test/next#three") == 0,
          "history: replace() replaces");
    dom_script(&f, "location.href='/elsewhere#x';", "history: another document");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_URL &&
              strcmp(ask.url, "http://view.test/elsewhere#x") == 0,
          "history: another address is still an ask");
    h.refuse = true;
    dom_script(&f, VIEW_ASSERT "location.hash='refused';assert(location.hash==='#three','refused: unchanged');",
               "history: a refused fragment");
    check(os64_dom_take_navigation(f.binding, &ask) && strcmp(ask.url, "http://view.test/next#refused") == 0,
          "history: a fragment the host refused is asked for instead");
    h.refuse = false;
    // A traversal, then its events.
    dom_script(&f, "var events=[];addEventListener('popstate',e=>events.push('pop:'+JSON.stringify(e.state)+':'+"
        "(e.state===history.state)+':'+(e instanceof PopStateEvent)+':'+e.bubbles+e.cancelable+e.hasUAVisualTransition));"
        "onhashchange=e=>events.push('hash:'+e.oldURL+'>'+e.newURL+':'+(e instanceof HashChangeEvent));",
        "history: listeners");
    check(os64_dom_history_moved(f.binding, "http://view.test/next#back", "{\"n\":7}", 7),
          "history: the host moves the document");
    os64_js_outcome_t outcome;
    os64_dom_history_event_t pop = {.state = "{\"n\":7}", .length = 7, .entry = os64_dom_history_entry(f.binding)};
    check(os64_dom_history_event(f.binding, &pop, &outcome) == OS64_JS_OK, "history: popstate");
    os64_dom_history_event_t hash = {true, "http://view.test/next#three", "http://view.test/next#back", NULL, 0, 0};
    check(os64_dom_history_event(f.binding, &hash, &outcome) == OS64_JS_OK, "history: hashchange");
    dom_script(&f, VIEW_ASSERT
        "assert(events.join()==='pop:{\"n\":7}:true:true:falsefalsefalse,hash:http://view.test/next#three>http://view.test/next#back:true',events.join());"
        "assert(location.href==='http://view.test/next#back'&&history.state.n===7);"
        "var e=new PopStateEvent('popstate');assert(e.state===null&&e.hasUAVisualTransition===false);"
        "var o={};e=new PopStateEvent('x',{state:o,hasUAVisualTransition:1,bubbles:true});assert(e.state===o&&e.hasUAVisualTransition===true&&e.bubbles);"
        "e=new HashChangeEvent('hashchange',{oldURL:'a',newURL:'b'});assert(e.oldURL==='a'&&e.newURL==='b');"
        "assert(new HashChangeEvent('x').oldURL==='');throws('TypeError',()=>PopStateEvent('x'));"
        "assert(Object.getPrototypeOf(PopStateEvent.prototype)===Event.prototype);",
        "history: what was heard");
    // An init dictionary that is a primitive other than undefined or null
    // is a TypeError (WebIDL § 3.2.17), for every Event interface alike;
    // undefined and null are an empty one. Codex round 2.
    dom_script(&f, VIEW_ASSERT
        "throws('TypeError',()=>new PopStateEvent('x',1));throws('TypeError',()=>new HashChangeEvent('x','bad'));"
        "throws('TypeError',()=>new MediaQueryListEvent('x',true));throws('TypeError',()=>new Event('x',0));"
        "assert(new PopStateEvent('x',null).state===null&&new HashChangeEvent('x',undefined).newURL===''&&"
        "new MediaQueryListEvent('x',null).media===''&&new Event('x',null).type==='x');"
        "var order=[];new Event({toString(){order.push('type');return 'x'}},{get bubbles(){order.push('init');return 1}});"
        "assert(order.join()==='type,init',order.join());",
        "event constructors: a primitive init is a TypeError, undefined and null are empty, the type converts first");
    check(!os64_dom_history_moved(f.binding, NULL, NULL, 0) && !os64_dom_history_moved(f.binding, "x", NULL, 3),
          "history: a move with no address, or a length with no state, is refused");
    os64_dom_history_event_t no_old = {true, NULL, "http://view.test/x", NULL, 0, 0};
    os64_dom_history_event_t no_new = {true, "http://view.test/x", NULL, NULL, 0, 0};
    os64_dom_history_event_t no_state = {false, NULL, NULL, NULL, 3, 0};
    check(os64_dom_history_event(f.binding, &no_old, &outcome) == OS64_JS_BAD_ARGUMENT &&
              os64_dom_history_event(f.binding, &no_new, &outcome) == OS64_JS_BAD_ARGUMENT,
          "history: a hashchange needs both addresses");
    check(os64_dom_history_event(f.binding, &no_state, &outcome) == OS64_JS_BAD_ARGUMENT &&
              os64_dom_history_event(f.binding, NULL, &outcome) == OS64_JS_BAD_ARGUMENT,
          "history: a popstate's length needs its state, and an event is needed");
    check(os64_dom_history_event(NULL, &pop, &outcome) == OS64_JS_BAD_ARGUMENT, "history: NULL binding");
    check(os64_dom_history_entry(NULL) == 0, "history: a NULL binding names no entry");
    os64_dom_set_history(f.binding, NULL);
    dom_script(&f, VIEW_ASSERT "assert(history.length===1,'no host: one entry');", "history: no host");
    fixture_free(&f);
}

static void dom_view_off_cases(void)
{
    DomFixture f = view_fixture(false, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    ViewFake v = {.view = {.width = 800, .height = 600}};
    os64_dom_view_provider_t provider = {fake_view_read, fake_view_scroll, &v, NULL, false, NULL, NULL, NULL, NULL};
    os64_dom_set_view(f.binding, &provider);
    HistoryFake h = {.length = 3};
    os64_dom_history_t host = {fake_history_update, fake_history_fragment, fake_history_length, &h};
    os64_dom_set_history(f.binding, &host);
    dom_script(&f, VIEW_ASSERT
        "for(const n of ['scrollX','pageYOffset','innerWidth','outerHeight','scroll','scrollTo','scrollBy','focus','blur',"
        "'onscroll','onresize','matchMedia','MediaQueryList','MediaQueryListEvent','getComputedStyle',"
        "'onpopstate','onhashchange','PopStateEvent','HashChangeEvent','CSSStyleDeclaration'])assert(!(n in window),n);"
        "assert(!('pushState' in history)&&!('replaceState' in history)&&!('state' in history)&&!('scrollRestoration' in history));"
        "assert(!('scrollingElement' in document)&&!('defaultView' in document)&&!('onscroll' in document.body)&&!('onscroll' in document));"
        "assert(history.length===1,'the classic length');"
        "var heard=0;addEventListener('scroll',()=>heard++);addEventListener('popstate',()=>heard++);"
        "location.hash='x';",
        "modern off: the view's names are absent");
    os64_dom_navigation_t ask;
    check(os64_dom_take_navigation(f.binding, &ask) && strcmp(ask.url, "http://view.test/page.html#x") == 0 &&
              h.fragments == 0,
          "modern off: a fragment is the ask it always was");
    dom_script(&f, "history.back();history.go(-2);", "modern off: two traversals");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_HISTORY && ask.delta == -2,
          "modern off: the last traversal asked wins, as before the arc");
    v.view.scroll_y = 50;
    os64_js_outcome_t outcome;
    check(!os64_dom_view_step(f.binding, &outcome), "modern off: the view owes no event");
    os64_dom_history_event_t pop = {.entry = os64_dom_history_entry(f.binding)};
    check(os64_dom_history_event(f.binding, &pop, &outcome) == OS64_JS_OK, "modern off: popstate is OK");
    dom_script(&f, VIEW_ASSERT "assert(heard===0,'nothing dispatched');", "modern off: nothing heard");
    fixture_free(&f);
}

/* What a history event carries is what it was owed with, and a script's
 * fragment navigation fires its popstate inside the script: the hash
 * setter's own rule, the synchronous popstate, and an owed event read
 * after other moves came between. */
static void dom_view_owed_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/p#a%20b");
    if (!fixture_ready(&f)) return;
    HistoryFake h = {.length = 1};
    os64_dom_history_t host = {fake_history_update, fake_history_fragment, fake_history_length, &h};
    os64_dom_set_history(f.binding, &host);
    dom_script(&f, VIEW_ASSERT
        "location.hash='a b';location.hash='#a b';location.hash='a%20b';"
        "assert(location.href==='http://view.test/p#a%20b','the fragment it has: nothing');",
        "owed: the hash setter's own rule");
    check(h.fragments == 0, "owed: a hash the address already has is no navigation (HTML's hash setter)");
    dom_script(&f, VIEW_ASSERT
        "location.hash='q\"<>`';assert(location.hash==='#q%22%3C%3E%60','the fragment percent-encode set');"
        "var log=[];addEventListener('popstate',e=>log.push('pop:'+JSON.stringify(e.state)+location.hash+':'+(e.state===history.state)));"
        "location.hash='x';log.push('after');history.pushState({n:1},'');"
        "assert(log.join()==='pop:null#x:true,after',log.join());"
        "var thrower=()=>{throw Error('a listener that throws')};addEventListener('popstate',thrower);"
        "location.hash='y';log.push('went on');removeEventListener('popstate',thrower);"
        "assert(log.join()==='pop:null#x:true,after,pop:null#y:true,went on',log.join());",
        "owed: a script's fragment navigation fires popstate inside it");
    check(h.fragments == 3, "owed: each fragment navigation reached the host");
    os64_js_outcome_t outcome;
    check(os64_dom_take_report(f.binding, &outcome) && strstr(outcome.message, "a listener that throws") != NULL,
          "owed: the throwing listener is reported, as a nested dispatch's is");
    dom_script(&f, "var heard=[];onhashchange=e=>heard.push(e.oldURL.split('#')[1]+'>'+e.newURL.split('#')[1]);"
        "addEventListener('popstate',e=>heard.push('pop:'+JSON.stringify(e.state)+':'+(e.state===history.state)));",
        "owed: listeners");
    uint64_t owed_for = os64_dom_history_entry(f.binding);
    check(os64_dom_history_moved(f.binding, "http://view.test/p#c", "{\"now\":3}", 9),
          "owed: another move comes before the owed events run");
    os64_dom_history_event_t hash = {true, "http://view.test/p#a", "http://view.test/p#b", NULL, 0, 0};
    os64_dom_history_event_t stale = {false, NULL, NULL, "{\"then\":1}", 10, owed_for};
    os64_dom_history_event_t current = {.state = "{\"now\":3}", .length = 9,
                                        .entry = os64_dom_history_entry(f.binding)};
    check(os64_dom_history_event(f.binding, &hash, &outcome) == OS64_JS_OK &&
              os64_dom_history_event(f.binding, &stale, &outcome) == OS64_JS_OK &&
              os64_dom_history_event(f.binding, &current, &outcome) == OS64_JS_OK,
          "owed: the events run");
    dom_script(&f, VIEW_ASSERT
        "assert(heard.join()==='a>b,pop:{\"then\":1}:false,pop:{\"now\":3}:true',heard.join());",
        "owed: each carries what it was owed with; only the current entry's is history.state");
    fixture_free(&f);
}

/* The arc's handler types are handlers only with the switch on, as
 * properties and as content attributes alike: with it off a
 * `<body onhashchange>` or a `<div onscroll>` is an ordinary attribute,
 * which an event the page dispatches itself does not run. */
static void dom_view_attribute_cases(void)
{
    for (int modern = 0; modern < 2; modern++) {
        DomFixture f = view_fixture(modern != 0, "http://view.test/page.html");
        if (!fixture_ready(&f)) continue;
        char source[1024];
        snprintf(source, sizeof(source), VIEW_ASSERT
            "var ran=[];document.body.setAttribute('onhashchange','ran.push(\"hash\")');"
            "document.body.setAttribute('onpopstate','ran.push(\"pop\")');"
            "var d=document.createElement('div');d.setAttribute('onscroll','ran.push(\"scroll\")');"
            "d.setAttribute('onresize','ran.push(\"resize\")');document.body.appendChild(d);"
            "dispatchEvent(new Event('hashchange'));dispatchEvent(new Event('popstate'));"
            "d.dispatchEvent(new Event('scroll'));d.dispatchEvent(new Event('resize'));"
            "assert(ran.join()===%s,ran.join());"
            "assert(typeof onhashchange===%s&&typeof d.onscroll===%s);",
            modern ? "'hash,pop,scroll,resize'" : "''", modern ? "'function'" : "'undefined'",
            modern ? "'function'" : "'undefined'");
        dom_script(&f, source, modern ? "attributes: the arc's handlers with the switch on"
                                      : "attributes: no arc handler with the switch off");
        check(os64_dom_listens(f.binding, "hashchange") == (modern != 0) &&
                  os64_dom_listens(f.binding, "scroll") == (modern != 0),
              "attributes: listens counts the arc's attributes only with the switch on");
        fixture_free(&f);
    }
}

/* Every binding allocation the slice's operations make, failed in turn:
 * the script sees QuotaExceededError (or the operation is whole), and what
 * it would have changed is as it was. */
static void dom_view_allocation_cases(void)
{
    static const char *const operations[] = {
        "history.pushState({a:[1,2,'three']},'','?n=1')",
        "history.replaceState('kept','','#r')",
        "matchMedia('(min-width: 1px)').addEventListener('change',()=>{})",
        "getComputedStyle(document.body).color",
        "location.hash='frag'",
        "addEventListener('popstate',e=>{globalThis.heard=e.state});location.hash='frag'",
        "history.state",
    };
    for (size_t op = 0; op < sizeof(operations) / sizeof(operations[0]); op++) {
        DomFixture f = view_fixture(true, "http://view.test/page.html");
        if (!fixture_ready(&f)) continue;
        ComputedFake c = {.document = f.document};
        HistoryFake h = {.length = 1};
        os64_dom_history_t host = {fake_history_update, fake_history_fragment, fake_history_length, &h};
        os64_dom_set_computed(f.binding, fake_computed, &c);
        os64_dom_set_history(f.binding, &host);
        size_t start = dom_attempts;
        dom_script(&f, operations[op], "view-allocation-baseline.js");
        size_t count = dom_attempts - start;
        fixture_free(&f);
        for (size_t cut = 1; cut <= count; cut++) {
            f = view_fixture(true, "http://view.test/page.html");
            if (!fixture_ready(&f)) break;
            c = (ComputedFake){.document = f.document};
            h = (HistoryFake){.length = 1};
            os64_dom_set_computed(f.binding, fake_computed, &c);
            os64_dom_set_history(f.binding, &host);
            char source[1024];
            snprintf(source, sizeof(source),
                     "var before=location.href;try{%s;globalThis.refused=false}catch(e){"
                     "if(e.name!=='QuotaExceededError')throw e;globalThis.refused=true}", operations[op]);
            size_t target = dom_attempts + cut;
            cut_arm(&binding_cut, target);
            int ok = dom_script(&f, source, "view-allocation-cut.js");
            cut_disarm(&binding_cut);
            dom_sweeps++;
            check(dom_attempts >= target, "view: injection point reached");
            if (ok)
                dom_script(&f, VIEW_ASSERT "assert(!refused||location.href===before,'a refusal moved the address');",
                           "view-allocation-caught.js");
            fixture_free(&f);
        }
    }
}

/* The host's half under the same sweep: a move, the two history events and
 * each kind of view step, every binding allocation each makes failed in
 * turn. A refused move answers false and leaves the address and the state
 * as they were; an event that could not be built or delivered reports
 * through its outcome; neither leaks (fixture_free counts). */
enum { HOST_MOVE, HOST_POP, HOST_POP_STALE, HOST_HASH, HOST_RESIZE, HOST_SCROLL, HOST_CHANGE, HOST_OPS };

static DomFixture host_op_fixture(int op, ViewFake *v, os64_dom_view_provider_t *provider)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return f;
    *v = (ViewFake){.view = {.width = 400, .height = 300}};
    *provider = (os64_dom_view_provider_t){fake_view_read, fake_view_scroll, v, NULL, false, NULL, NULL, NULL, NULL};
    os64_dom_set_view(f.binding, provider);
    dom_script(&f, "globalThis.heard=[];"
        "addEventListener('popstate',e=>heard.push('pop:'+JSON.stringify(e.state)));"
        "onhashchange=e=>heard.push('hash:'+e.newURL);"
        "addEventListener('scroll',()=>heard.push('scroll'));"
        "var mq=matchMedia('(min-width: 500px)');mq.onchange=e=>heard.push('change:'+e.matches+':'+e.media);"
        "history.replaceState({was:1},'');",
        "host op: listeners");
    if (op == HOST_RESIZE)
        dom_script(&f, "addEventListener('resize',()=>heard.push('resize'));", "host op: resize listener");
    return f;
}

static bool host_op(DomFixture *f, ViewFake *v, int op, os64_js_status_t *status)
{
    os64_js_outcome_t outcome = {0};
    *status = OS64_JS_OK;
    switch (op) {
    case HOST_MOVE:
        return os64_dom_history_moved(f->binding, "http://view.test/page.html#moved", "{\"n\":1}", 7);
    case HOST_POP: {
        os64_dom_history_event_t pop = {.entry = os64_dom_history_entry(f->binding)};
        *status = os64_dom_history_event(f->binding, &pop, &outcome);
        return true;
    }
    case HOST_POP_STALE: {
        // Owed for an entry that is no longer the current one: its state
        // is read from the JSON it carried.
        os64_dom_history_event_t pop = {.state = "{\"old\":2}", .length = 9,
                                        .entry = os64_dom_history_entry(f->binding) + 1};
        *status = os64_dom_history_event(f->binding, &pop, &outcome);
        return true;
    }
    case HOST_HASH: {
        os64_dom_history_event_t hash = {true, "http://view.test/page.html#old", "http://view.test/page.html",
                                         NULL, 0, 0};
        *status = os64_dom_history_event(f->binding, &hash, &outcome);
        return true;
    }
    case HOST_RESIZE:
        v->view.height = 320;            // the list reads only the width
        break;
    case HOST_SCROLL:
        v->view.scroll_y = 25;
        break;
    case HOST_CHANGE:
        v->view.width = 800;
        break;
    }
    bool ran = os64_dom_view_step(f->binding, &outcome);
    *status = outcome.status;
    return ran;
}

static void dom_view_host_allocation_cases(void)
{
    // What the page heard, as JS string literals.
    static const char *const heard[HOST_OPS] = {
        "''", "'pop:{\"was\":1}'", "'pop:{\"old\":2}'", "'hash:http://view.test/page.html'", "'resize'", "'scroll'",
        "'change:true:(min-width: 500px)'",
    };
    for (int op = 0; op < HOST_OPS; op++) {
        ViewFake v;
        os64_dom_view_provider_t provider;
        DomFixture f = host_op_fixture(op, &v, &provider);
        if (!fixture_ready(&f)) continue;
        os64_js_status_t status;
        size_t start = dom_attempts;
        bool done = host_op(&f, &v, op, &status);
        size_t count = dom_attempts - start;
        check(done && status == OS64_JS_OK, "host op: the baseline runs");
        char source[1024];
        snprintf(source, sizeof(source), VIEW_ASSERT "assert(heard.join()===%s,heard.join());", heard[op]);
        dom_script(&f, source, "host op: the baseline is heard");
        fixture_free(&f);
        for (size_t cut = 1; cut <= count; cut++) {
            f = host_op_fixture(op, &v, &provider);
            if (!fixture_ready(&f)) break;
            size_t target = dom_attempts + cut;
            cut_arm(&binding_cut, target);
            done = host_op(&f, &v, op, &status);
            cut_disarm(&binding_cut);
            dom_sweeps++;
            check(dom_attempts >= target, "host op: injection point reached");
            if (op == HOST_MOVE && !done)
                dom_script(&f, VIEW_ASSERT "assert(location.href==='http://view.test/page.html'&&history.state.was===1,"
                               "'a refused move changed the document');",
                           "host op: a refused move");
            else if (op == HOST_MOVE)
                dom_script(&f, VIEW_ASSERT "assert(location.hash==='#moved'&&history.state.n===1);", "host op: moved");
            // Whatever the cut cost, the binding is whole: a page task runs.
            dom_script(&f, VIEW_ASSERT "assert(Array.isArray(heard)&&mq.media==='(min-width: 500px)');",
                       "host op: the binding after a cut");
            fixture_free(&f);
        }
    }
}

/* Edges a hostile page reaches for: a query nested past libgarb's depth or
 * a megabyte long, a NUL inside a name or a query (a script string's NUL
 * is U+FFFD by the time a C string sees it, so it ends nothing), and a
 * state exactly at its cap and one byte past it. */
static void dom_view_edge_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    ViewFake v = {.view = {.width = 800, .height = 600}};
    os64_dom_view_provider_t provider = {fake_view_read, fake_view_scroll, &v, NULL, false, NULL, NULL, NULL, NULL};
    os64_dom_set_view(f.binding, &provider);
    ComputedFake c = {.document = f.document};
    os64_dom_set_computed(f.binding, fake_computed, &c);
    dom_script(&f, VIEW_ASSERT
        "var deep=matchMedia('('.repeat(100000)+')'.repeat(100000));assert(!deep.matches&&deep.media==='not all');"
        "var q='(width)';for(var i=0;i<60;i++)q='('+q+')';var nested=matchMedia(q);"
        "assert(nested.matches&&nested.media===q,'nested within the bound: read once a level');"
        "var long=matchMedia('(min-width: 1px) and '.repeat(50000)+'(color)');assert(long.matches,'a long list');"
        "var big=matchMedia('x'.repeat(1<<20));assert(!big.matches&&big.media.length===1<<20,'a long unknown type');"
        "assert(!matchMedia('screen\\0, print').matches,'a NUL is part of the type, not its end');"
        "assert(matchMedia('screen\\0, print').media==='screen\\ufffd, print');"
        "assert(getComputedStyle(document.body).getPropertyValue('color\\0')==='','a NUL is part of the name');",
        "edges: queries and names");
    fixture_free(&f);
    /* The large media lists above consume native storage independently of
     * history's JSON cap. Test that boundary with a fresh binding. */
    f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, VIEW_ASSERT
        "var stateCap=2*1024*1024;"
        "history.pushState('x'.repeat(stateCap-2),'');assert(history.state.length===stateCap-2,'JSON exactly at the cap');"
        "throws('QuotaExceededError',()=>history.pushState('x'.repeat(stateCap-1),''));"
        "assert(history.state.length===stateCap-2,'a refusal keeps the state');"
        "throws('QuotaExceededError',()=>history.pushState({k:'x'.repeat(stateCap-6)},''));",
        "edges: history state's cap");
    fixture_free(&f);
}

/* A VIEW TOLD BY READS (told_by_reads, a frame's): a size a script read
 * before the view step first ran is what the page was told, so a size the
 * view leaves it for is announced; once the step has run, it compares
 * with its own last run, and a read never swallows a `resize`. */
static void dom_view_told_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    ViewFake v = {.view = {.width = 200, .height = 100}};
    os64_dom_view_provider_t provider = {fake_view_read, fake_view_scroll, &v, NULL, true, NULL, NULL, NULL, NULL};
    os64_dom_set_view(f.binding, &provider);
    dom_script(&f, "var heard=[];addEventListener('resize',()=>heard.push(innerWidth));var w0=innerWidth;",
               "told: a read before the first step");
    v.view.width = 250;
    check(view_step(&f, "told: corrected"), "told: a size read before the first step is corrected by a resize");
    v.view.width = 300;
    dom_script(&f, "var w1=innerWidth;", "told: a read after the step");
    check(view_step(&f, "told: not swallowed"), "told: a read after the first step does not swallow the resize");
    check(!view_step(&f, "told: done"), "told: then nothing");
    dom_script(&f, VIEW_ASSERT "assert(heard.join()==='250,300','heard '+heard.join());", "told: what was heard");
    fixture_free(&f);
}

/* The window's place on the display (CSSOM View's screenX and screenY,
 * with their old names screenLeft and screenTop): the host's position
 * door, asked at every read, so a window moved between two reads answers
 * where it is; 0 and 0 with no door. */
static int32_t view_at_x, view_at_y;
static unsigned view_at_asks;
static void fake_view_position(void *opaque, int32_t *x, int32_t *y)
{
    (void)opaque;
    view_at_asks++;
    *x = view_at_x;
    *y = view_at_y;
}

static void dom_view_position_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    ViewFake v = {.view = {.width = 800, .height = 600, .outer_width = 820, .outer_height = 700}};
    os64_dom_view_provider_t provider = {fake_view_read, fake_view_scroll, &v, NULL, false, NULL, NULL, NULL, NULL};
    os64_dom_set_view(f.binding, &provider);
    dom_script(&f, VIEW_ASSERT "assert(screenX===0&&screenY===0&&screenLeft===0&&screenTop===0,'no door reads 0');",
               "view: the window's place without a door");
    provider.position = fake_view_position;
    os64_dom_set_view(f.binding, &provider);
    view_at_x = 140;
    view_at_y = -12;
    view_at_asks = 0;
    unsigned reads = v.reads;
    dom_script(&f, VIEW_ASSERT
        "assert(screenX===140&&screenLeft===140&&screenY===-12&&screenTop===-12,'the place');"
        "var d=Object.getOwnPropertyDescriptor(window,'screenX');"
        "assert(d&&d.get.name==='get screenX'&&d.get.length===0&&d.enumerable&&d.configurable&&typeof d.set==='function',"
        "'an accessor on window, [Replaceable]');"
        "var names=Object.keys(window);"
        "assert(names.indexOf('innerHeight')<names.indexOf('screenX')&&names.indexOf('screenTop')<names.indexOf('outerWidth'),"
        "'CSSOM View order');",
        "view: the window's place, read from the host");
    check(view_at_asks == 4 && v.reads == reads, "view: each read asks the position door, and not the view");
    view_at_x = 300;
    view_at_y = 25;
    dom_script(&f, VIEW_ASSERT "assert(screenX===300&&screenY===25&&screenLeft===300&&screenTop===25,'moved');",
               "view: a window moved since answers where it is");
    dom_script(&f, VIEW_ASSERT "screenX=7;assert(screenX===7&&screenY===25,'[Replaceable]');",
               "view: a page may assign over screenX");
    fixture_free(&f);
}

/* THE STYLE SPLIT (DOM_D11.md, the inline style): a longhand inside a
 * shorthand declaration is read from it, and setting or removing it
 * writes the shorthand, in its place, as the rest of its longhands, each
 * keeping its !important, by libgarb's writer (garb_val_write); a
 * declaration the writer refuses stays whole. Each case was compared with
 * Chrome 159, whose answer is named where ours differs. */
static void dom_view_style_split_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/split.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='color:red; margin:1px 2px; width:3px';"
        "assert(s.marginTop==='1px'&&s.marginRight==='2px'&&s.getPropertyValue('margin-left')==='2px','read inside');"
        "s.marginTop='5px';"
        "assert(attr()==='color:red;margin-right:2px;margin-bottom:1px;margin-left:2px; width:3px;margin-top:5px;',attr());"
        "assert([...s].join()==='color,margin-right,margin-bottom,margin-left,width,margin-top',[...s].join());"
        "s.cssText='color:red; margin:1px 2px; width:3px';"
        "assert(s.removeProperty('margin-left')==='2px','the removed value');"
        "assert([...s].join()==='color,margin-top,margin-right,margin-bottom,width',[...s].join());"
        "s.cssText='outline:1px solid red';assert(s.length===3);"
        "s.outlineColor='';assert(s.length===2,'2: '+attr());s.outlineStyle='';assert(s.length===1);"
        "s.outlineWidth='';assert(s.length===0,attr());",
        "split: in place, a removal, one longhand at a time");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='margin:1px !important; color:red';assert(s.getPropertyPriority('margin-top')==='important');"
        "s.marginTop='5px';"
        "assert(attr()==='margin-right:1px!important;margin-bottom:1px!important;margin-left:1px!important; color:red;margin-top:5px;',attr());"
        "assert(s.getPropertyPriority('margin-right')==='important'&&s.getPropertyPriority('margin-top')==='');"
        "s.cssText='margin:1px !important; color:red';s.setProperty('margin-top','5px','important');"
        "assert(['top','right','bottom','left'].every(e=>s.getPropertyPriority('margin-'+e)==='important')&&s.marginTop==='5px');"
        "s.cssText='margin:1px !important; color:red';"
        "assert(s.removeProperty('margin-top')==='1px'&&s.length===4&&s.getPropertyPriority('margin-left')==='important');",
        "split: !important kept");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='margin-top:9px; margin:1px; margin-top:7px';"
        "assert(s.marginTop==='7px'&&s.margin==='1px','a longhand after; Chrome reads margin 7px 1px 1px');"
        "assert(s.removeProperty('margin-top')==='7px'&&attr()==='margin-right:1px;margin-bottom:1px;margin-left:1px;',attr());"
        "s.cssText='margin-top:9px; margin:1px';"
        "assert(s.marginTop==='1px'&&s.removeProperty('margin-top')==='1px'&&s.length===3,'a longhand before');"
        "s.cssText='margin:1px !important; margin-top:7px';assert(s.marginTop==='1px','the important declaration wins');",
        "split: a longhand before and after its shorthand");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='border:1px solid red';s.borderTopColor='blue';"
        "assert(s.length===12&&s.borderTopColor==='blue'&&s.borderTopWidth==='1px'&&s.borderBottomColor==='red',attr());"
        "assert(s.borderTop===''&&s.borderColor===''&&s.border==='','a shorthand built from longhands is owed');"
        "s.cssText='border-top:1px solid red';s.borderColor='blue';"
        "assert(attr()==='border-top-width:1px;border-top-style:solid;border-color:blue;',attr());"
        "s.cssText='border:1px solid red';s.removeProperty('border-top');assert(s.length===9&&s.borderColor==='');"
        "s.cssText='border:1px solid red; border-top:2px dashed blue';"
        "assert(s.borderTopColor==='blue'&&s.removeProperty('border-top-color')==='blue');"
        "assert(s.length===11&&s.borderTopWidth==='2px'&&s.borderTopStyle==='dashed',attr());"
        "s.cssText='border-color:red green';s.removeProperty('border-left-color');"
        "assert(s.length===3&&s.borderTopColor==='red'&&s.borderRightColor==='green'"
        "&&s.borderBottomColor==='red'&&s.borderLeftColor==='',attr());",
        "split: two shorthands reach one longhand");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='margin:var(--x) 2px';assert(s.marginTop===''&&s.margin==='var(--x) 2px');"
        "s.marginTop='5px';assert(attr()==='margin:var(--x) 2px;margin-top:5px;'&&s.marginTop==='5px',attr());"
        "s.cssText='margin:var(--x)';s.removeProperty('margin-left');assert(s.margin==='var(--x)','a held value is refused');"
        "s.cssText='margin:inherit';assert(s.marginTop==='inherit');s.marginTop='1px';"
        "assert(attr()==='margin-right:inherit;margin-bottom:inherit;margin-left:inherit;margin-top:1px;',attr());"
        "s.cssText='margin:initial';s.removeProperty('margin-top');assert(s.length===3&&s.marginLeft==='initial');"
        "s.cssText='margin:revert !important';s.removeProperty('margin-left');"
        "assert(s.length===3&&s.marginTop==='revert'&&s.getPropertyPriority('margin-top')==='important');"
        "s.cssText='border-top:unset';s.removeProperty('border-top-style');assert(s.length===2&&s.borderTopColor==='unset');",
        "split: var() and the CSS-wide keywords");
    /* A shorthand that sets the longhand and cannot answer for it answers
     * "", with its own importance, over an earlier declaration; Chrome 159
     * reads the same for var(), and the value where ours refuses `font`
     * (DEBTS.md). */
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function both(p){return s.getPropertyValue(p)+'|'+s.getPropertyPriority(p)}"
        "s.cssText='margin-left: 5px; margin: var(--x)';assert(both('margin-left')==='|',both('margin-left'));"
        "s.cssText='margin: var(--x) !important; margin-left: 5px';"
        "assert(both('margin-left')==='|important',both('margin-left'));"
        "s.cssText='margin: var(--x); margin-left: 5px';assert(both('margin-left')==='5px|',both('margin-left'));"
        "s.cssText='font-weight: 700; font: 12px serif';"
        "assert(both('font-weight')==='|',both('font-weight'));"
        "s.cssText='font: 12px serif !important; font-weight: 700';"
        "assert(both('font-weight')==='|important',both('font-weight'));"
        "s.cssText='font: 12px serif; font-weight: 700';"
        "assert(both('font-weight')==='700|',both('font-weight'));",
        "split: a shorthand that cannot answer is in force");
    /* One that can answer answers, with its own importance, over an earlier
     * declaration, as Chrome 159 does. */
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function both(p){return s.getPropertyValue(p)+'|'+s.getPropertyPriority(p)}"
        "s.cssText='background-color: red; background: blue';"
        "assert(both('background-color')==='blue|',both('background-color'));"
        "s.cssText='background: blue !important; background-color: red';"
        "assert(both('background-color')==='blue|important',both('background-color'));",
        "split: a shorthand that can answer is in force");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='margin:1px 2px 3px 4px';s.marginTop='5px';var t=s.cssText;"
        "assert(t==='margin-right:2px;margin-bottom:3px;margin-left:4px;margin-top:5px;',t);s.cssText=s.cssText;"
        "assert(s.cssText===t,'kept as written; Chrome writes margin: 5px 2px 3px 4px;');"
        "s.cssText='margin:1px; color:red';s.marginTop='5px';"
        "assert(s.removeProperty('margin')===''&&attr()===' color:red;',attr());"
        "s.cssText='margin:1px; color:red';s.removeProperty('margin-top');s.margin='3px';"
        "assert(attr()===' color:red;margin:3px;'&&[...s].join()==='color,margin-top,margin-right,margin-bottom,margin-left',attr());",
        "split: cssText, and the shorthand over its split");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='margin-block:1px 2px';s.marginBlockStart='5px';"
        "assert(attr()==='margin-bottom:2px;margin-block-start:5px;'&&[...s].join()==='margin-bottom,margin-top',attr());"
        "s.cssText='inset-inline:30%';s.insetInlineStart='';assert(attr()==='right:30%;'&&s.length===1,attr());"
        "s.insetInlineEnd='';assert(s.length===0);"
        "s.cssText='margin:1px';s.marginInlineStart='5px';"
        "assert(attr()==='margin-top:1px;margin-right:1px;margin-bottom:1px;margin-inline-start:5px;'&&s.length===4,attr());"
        "s.cssText='margin-left:3px';assert(s.marginInlineStart==='3px');s.removeProperty('margin-inline-start');"
        "assert(s.length===0);"
        "s.cssText='margin:1px';assert(s.marginInlineStart==='1px');"
        "s.cssText='margin-block:1px 2px';assert(s.marginTop==='1px'&&s.marginBottom==='2px');",
        "split: flow-relative names are their physical longhands");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='text-decoration:underline dotted red';"
        "assert(s.textDecorationLine===''&&s.textDecoration==='underline dotted red','a refused read; the shorthand by name');"
        /* libgarb reads text-decoration as its line alone, so removing the
         * line covers it whole, as it did before the split (DEBTS.md). */
        "s.removeProperty('text-decoration-line');assert(s.length===0,attr());"
        "s.cssText='font:bold 12px serif';s.fontWeight='400';"
        "assert(attr()==='font:bold 12px serif;font-weight:400;'&&s.fontWeight==='400',attr());"
        "s.cssText='font:inherit';s.fontWeight='400';assert(s.fontFamily==='inherit'&&attr().indexOf('font:')<0,attr());"
        /* A refusal met partway through a split keeps the declaration
         * whole, with nothing of the split left in front of it. */
        "s.cssText='mask:linear-gradient(red, blue) no-repeat';s.maskRepeat='repeat-x';"
        "assert(attr()==='mask:linear-gradient(red, blue) no-repeat;mask-repeat:repeat-x;'&&s.maskRepeat==='repeat-x'"
        "&&s.maskClip==='border-box'&&s.maskImage==='','a read refuses only the value it would write');",
        "split: the refused families stay whole, but for a CSS-wide keyword");
    /* `background` splits, its attachment with it: libgarb reads it, and a
     * `fixed` or `local` it draws as `scroll` is kept as written (DEBTS.md). */
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='background:red';s.backgroundColor='blue';"
        "assert(attr()==='background-image:none;background-repeat:repeat;background-position-x:0%;"
        "background-position-y:0%;background-size:auto auto;background-attachment:scroll;"
        "background-origin:padding-box;background-clip:border-box;background-color:blue;',attr());"
        "s.cssText='background:url(a.png) fixed red';"
        "assert(s.backgroundAttachment==='fixed'&&s.backgroundColor==='red'"
        "&&s.backgroundImage==='url(\"a.png\")'&&s.length===9,'a fixed attachment reads back');"
        "assert(s.removeProperty('background-attachment')==='fixed'&&s.length===8"
        "&&s.backgroundColor==='red',attr());"
        "s.cssText='background:url(a.png) local, blue';"
        "assert(s.backgroundAttachment==='local, scroll',s.backgroundAttachment);"
        "s.backgroundAttachment='fixed';assert(s.backgroundAttachment==='fixed'&&s.backgroundColor==='blue',attr());"
        /* The colour is written before the gradient the writer refuses,
         * and is taken back with the rest of the split. */
        "s.cssText='background:linear-gradient(red, blue) red';s.backgroundRepeat='no-repeat';"
        "assert(attr()==='background:linear-gradient(red, blue) red;background-repeat:no-repeat;',attr());",
        "split: a background splits, its attachment kept");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "s.cssText='padding:calc(1px + 2em) min(10%, 3px)';s.removeProperty('padding-top');"
        "assert(s.paddingRight==='min(10%, 3px)'&&s.paddingBottom==='calc(1px + 2em)',attr());"
        "s.cssText='margin:1.0000001px 2.5e-7px';s.removeProperty('margin-top');"
        "assert(s.marginRight==='2.5e-7px'&&s.marginBottom==='1.0000001px','exact; Chrome writes six digits');"
        "s.cssText='list-style:url(\"a b.png\") inside';s.listStyleType='circle';"
        "assert(s.listStyleImage==='url(\"a b.png\")'&&s.listStylePosition==='inside'&&s.listStyleType==='circle',attr());"
        "s.cssText='grid-area:span 2 / a';s.gridRowEnd='3';"
        "assert(s.gridRowStart==='span 2'&&s.gridColumnStart==='a'&&s.gridColumnEnd==='a'&&s.gridRowEnd==='3',attr());"
        "s.cssText='animation:1s \"quoted name\", 2s plain';s.animationDelay='';"
        "assert(s.animationName==='quoted\\\\ name, plain'&&s.length===7,attr());"
        "s.cssText='border-color:#0f08 hsl(120 50% 50%) red blue';s.removeProperty('border-top-color');"
        "assert(s.borderRightColor==='rgb(63.75, 191.25, 63.75)'&&s.borderLeftColor==='blue',attr());"
        "s.cssText='border-color:#0f08 red';assert(s.borderTopColor==='rgba(0, 255, 0, 0.5333333333333333)',s.borderTopColor);"
        "var long='n'.repeat(600);s.cssText='animation:1s '+long;assert(s.animationName===long,'a value past the stack buffer');"
        "s.cssText='animation:1s '+long+'; animation:2s short';assert(s.animationName==='short');"
        "s.cssText='animation:1s short; animation:2s '+long;assert(s.animationName===long);",
        "split: the kinds the writer writes");
    /* A colour written as a keyword is given back as that keyword,
     * lowercase, and one written any other way as rgb(), as Chrome 159
     * gives them; an omitted background colour is `transparent`. */
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "function bg(t){s.cssText='background:'+t;return s.backgroundColor}"
        "assert(bg('blue')==='blue'&&bg('BLUE')==='blue'&&bg('RebeccaPurple')==='rebeccapurple','a named colour');"
        "assert(bg('transparent')==='transparent'&&bg('url(a.png)')==='transparent',bg('url(a.png)'));"
        "assert(bg('currentColor')==='currentcolor',bg('currentColor'));"
        "assert(bg('#00f')==='rgb(0, 0, 255)'&&bg('rgb(0 0 255)')==='rgb(0, 0, 255)'"
        "&&bg('hsl(240 100% 50%)')==='rgb(0, 0, 255)','not a keyword: '+bg('hsl(240 100% 50%)'));"
        "assert(bg('#0000ff80')==='rgba(0, 0, 255, 0.5019607843137255)','every digit; Chrome writes 0.5: '+bg('#0000ff80'));"
        "s.cssText='border:1px solid Red';assert(s.borderTopColor==='red',s.borderTopColor);"
        "s.cssText='outline:1px solid red';assert(s.outlineColor==='red',s.outlineColor);"
        "s.cssText='border:1px solid red';s.borderTopWidth='2px';"
        "assert(attr().indexOf('border-right-color:red;')>=0,attr());",
        "split: a colour keyword is given back as written");
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "s.cssText='--a:'+'x'.repeat(65490)+';margin:1px';"
        "throws('QuotaExceededError',()=>s.removeProperty('margin-top'));assert(s.margin==='1px','unchanged');"
        "s.cssText='--a:'+'x'.repeat(65400)+';border:1px solid red';"
        "throws('QuotaExceededError',()=>{s.borderTopColor='blue'});"
        "assert(b.getAttribute('style').length===65425,'a split that grew its room first is held to the quota too');",
        "split: a split past the style's quota throws, and changes nothing");
    /* CSSOM's removeProperty updates the style attribute only when it
     * removed something (cssom mutationrecord-003 and -004). */
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "var mo=new MutationObserver(()=>{});mo.observe(b,{attributes:true});"
        "s.removeProperty('color');assert(!b.hasAttribute('style')&&mo.takeRecords().length===0,'no style attribute made');"
        "b.setAttribute('style','margin:1px  ');mo.takeRecords();"
        "s.removeProperty('color');s.color='';s.setProperty('color','');s.removeProperty('--a');"
        "assert(attr()==='margin:1px  '&&mo.takeRecords().length===0,attr());"
        "s.cssText='font:bold 12px serif';mo.takeRecords();s.removeProperty('font-weight');"
        "assert(attr()==='font:bold 12px serif'&&mo.takeRecords().length===0,'a refused family is not split: '+attr());"
        "s.cssText='margin:1px';mo.takeRecords();s.removeProperty('margin-top');"
        "assert(mo.takeRecords().length===1&&s.length===3,'a removal that split');"
        "s.removeProperty('margin-left');assert(mo.takeRecords().length===1&&s.length===2,'a removal');",
        "split: a removal that matches nothing writes nothing and queues no record");
    /* A set to the value the declaration already has rewrites the
     * attribute and queues a record; Chrome 159 queues none (DEBTS.md). */
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "var mo=new MutationObserver(()=>{});mo.observe(b,{attributes:true});"
        "s.cssText='color: red';mo.takeRecords();s.color='red';var n=mo.takeRecords().length;"
        "assert(n===1&&b.getAttribute('style')==='color:red;',n+' '+b.getAttribute('style'));",
        "split: a set to the value already there is written again");
    fixture_free(&f);
}

/* With the Modern Web switch off, `background-attachment` is a name the
 * reading does not know, and `background` reads as it did before libgarb
 * read the longhand: the word is taken and dropped, so the shorthand cannot
 * answer for a longhand in it and a set inside it leaves it whole. */
static void dom_view_style_split_off_cases(void)
{
    DomFixture f = view_fixture(false, "http://view.test/split.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, VIEW_ASSERT
        "var b=document.createElement('div');document.body.appendChild(b);var s=b.style;"
        "function attr(){return b.getAttribute('style')}"
        "assert(!('backgroundAttachment' in s),'the longhand is unknown');"
        "s.cssText='background:url(a.png) fixed red';"
        "assert(s.length===8&&s.backgroundColor===''&&s.getPropertyValue('background-attachment')==='',"
        "'the word is taken and dropped: '+s.length+' '+s.backgroundColor);"
        "s.backgroundColor='blue';"
        "assert(attr()==='background:url(a.png) fixed red;background-color:blue;',attr());"
        "s.cssText='background:red';s.backgroundColor='blue';"
        "assert(attr()==='background:red;background-color:blue;',attr());"
        "s.cssText='background-attachment:fixed';"
        "assert(s.length===0&&s.getPropertyValue('background-attachment')==='',s.length);",
        "split, modern off: a background keeps its attachment word and does not split");
    fixture_free(&f);
}

static void dom_view_cases(void)
{
    dom_view_scroll_cases();
    dom_view_position_cases();
    dom_view_scrolling_element_cases();
    dom_view_event_cases();
    dom_view_told_cases();
    dom_view_computed_cases();
    dom_view_history_cases();
    dom_view_off_cases();
    dom_view_edge_cases();
    dom_view_owed_cases();
    dom_view_attribute_cases();
    dom_view_style_split_cases();
    dom_view_style_split_off_cases();
}
#undef VIEW_ASSERT
