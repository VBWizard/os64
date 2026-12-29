/* ELEMENT.SCROLLINTOVIEW (MEMBERS.md § scrollIntoView; slice 4a's design
 * state § 3.1 and its lifecycle table): the argument converted as WebIDL
 * converts the union, one `reveal` call a scroll, the promise settled at
 * the binding's next view step and not before, a step owed whatever moved
 * and the host told so for each promise kept, whatever its target,
 * no call for a target outside the window's tree and one for a connected
 * element with no box, a rejected promise for a bad enum or a failed
 * scroll, the budget's stop thrown and never taken as a rejection, the
 * view alone moved by a provider with no `reveal`, and the promises let
 * go unsettled by a closing binding. Uses test_dom_view.inc's fake view. */

typedef struct {
    ViewFake view;
    unsigned reveals, steps_owed;
    os64_dom_reveal_t how;
    const os64_html_node_t *element;
    bool unlaid;    /* answer that no current layout could be made */
} RevealFake;

static bool fake_reveal(void *opaque, const os64_html_node_t *element, const os64_dom_reveal_t *how,
                        os64_dom_geometry_stats_t *cost)
{
    RevealFake *r = opaque;
    r->reveals++;
    r->how = *how;
    r->element = element;
    cost->layouts = 1;
    return !r->unlaid;
}

static void fake_reveal_owed(void *opaque)
{
    ((RevealFake *)opaque)->steps_owed++;
}

static void fake_reveal_read(void *opaque, os64_dom_view_t *out)
{
    fake_view_read(&((RevealFake *)opaque)->view, out);
}

static bool fake_reveal_scroll(void *opaque, double x, double y, os64_dom_geometry_stats_t *cost)
{
    return fake_view_scroll(&((RevealFake *)opaque)->view, x, y, cost);
}

static bool reveal_step(DomFixture *f)
{
    os64_js_outcome_t out;
    bool ran = os64_dom_view_step(f->binding, &out);
    if (ran && out.status != OS64_JS_OK) fprintf(stderr, "members: view step: %d %s\n", out.status, out.message);
    check(!ran || out.status == OS64_JS_OK, "members: a view step's task completes");
    return ran;
}

/* What a page puts on Object.prototype and Array.prototype reaches no
 * scrollIntoView: with an `interrupted` there that throws when set, one
 * that is not writable, or one whose setter keeps nothing, and a throwing
 * setter for each index the kept promises use, the promise resolves, at
 * once with no view and at the step with one, and its result holds
 * `interrupted` false as its own data property. The scripts use no array
 * while the prototypes are changed. */
#define REVEAL_POISON \
    "function poison(kind){var d=kind==='frozen'?{configurable:true,writable:false,value:'inherited'}:" \
    "{configurable:true,get(){return 'inherited'},set(){if(kind==='throw')throw Error('asked');}};" \
    "Object.defineProperty(Object.prototype,'interrupted',d);" \
    "for(var i=0;i<4;i++)Object.defineProperty(Array.prototype,i,{configurable:true," \
    "get(){return undefined},set(){throw Error('Array.prototype asked');}});}" \
    "function clean(){delete Object.prototype.interrupted;for(var i=0;i<4;i++)delete Array.prototype[i];}" \
    "function own(r){var d=Object.getOwnPropertyDescriptor(r,'interrupted');" \
    "return d?String(d.value)+(d.writable&&d.enumerable&&d.configurable?' data':' odd'):'inherited';}"

static void members_reveal_prototype_cases(void)
{
    static const char *const kinds[] = {"throw", "frozen", "quiet"};
    for (int with_view = 0; with_view < 2; with_view++) {
        DomFixture f = fixture_new(NULL);
        if (!fixture_ready(&f)) return;
        RevealFake r = {.view = {.view = {800, 457, 800, 500, 0, 0, false, false}}};
        os64_dom_view_provider_t provider = {fake_reveal_read, fake_reveal_scroll, &r, NULL, false, NULL, fake_reveal,
                                             fake_reveal_owed, NULL};
        if (with_view) os64_dom_set_view(f.binding, &provider);
        for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
            char script[2048];
            snprintf(script, sizeof(script), REVEAL_POISON
                     "globalThis.out={};poison('%s');"
                     "try{for(var n=0;n<2;n++)document.body.scrollIntoView().then("
                     "function(r){out['r'+(out.n=(out.n|0)+1)]=own(r);},function(e){out.rejected=e.message;});}"
                     "catch(e){clean();throw e;}",
                     kinds[k]);
            dom_script(&f, script, "members: scrollIntoView beside a changed prototype");
            while (reveal_step(&f)) {}
            char read[2048];
            snprintf(read, sizeof(read), MEMBERS_ASSERT REVEAL_POISON
                     "clean();assert(out.rejected===undefined,'rejected: '+out.rejected);"
                     "assert(out.r1==='false data'&&out.r2==='false data','%s %s: '+out.r1+', '+out.r2);",
                     with_view ? "at the step" : "at once", kinds[k]);
            dom_script(&f, read, "members: scrollIntoView's result is its own");
        }
        fixture_free(&f);
    }
}

static void members_reveal_cases(void)
{
    members_reveal_prototype_cases();
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    /* No view at all: settled at once, a plain ScrollResult. */
    dom_script(&f, MEMBERS_ASSERT
        "var d=Object.getOwnPropertyDescriptor(Element.prototype,'scrollIntoView');"
        "assert(d&&typeof d.value==='function'&&d.value.length===0&&d.value.name==='scrollIntoView'&&d.writable&&d.configurable);"
        "assert(!('scrollIntoView' in document.createTextNode('t')),'a text node has none');"
        "var h=document.createElement('div');h.innerHTML='<svg><rect/></svg>';"
        "assert(typeof h.firstChild.firstChild.scrollIntoView==='function','an svg rect has it');"
        "throws('TypeError',()=>d.value.call(document));"
        "globalThis.got=[];var p=document.body.scrollIntoView();assert(p instanceof Promise);"
        "p.then(r=>got.push(Object.getPrototypeOf(r)===Object.prototype&&r.interrupted===false&&"
        "Object.keys(r).join()==='interrupted'));",
        "members: scrollIntoView with no view");
    dom_script(&f, MEMBERS_ASSERT "assert(got.join()==='true',got.join());", "members: settled with no view");
    RevealFake r = {.view = {.view = {800, 457, 800, 500, 0, 0, false, false}}};
    os64_dom_view_provider_t provider = {fake_reveal_read, fake_reveal_scroll, &r, NULL, false, NULL, fake_reveal,
                                         fake_reveal_owed, NULL};
    os64_dom_set_view(f.binding, &provider);
    while (reveal_step(&f)) {}
    check(!os64_dom_view_owed(f.binding), "members: no step owed before a call");
    /* The union's conversion: each argument is one reveal with its options. */
    static const struct { const char *arg; uint8_t block, inline_axis; bool nearest; } kArgs[] = {
        {"", OS64_DOM_ALIGN_START, OS64_DOM_ALIGN_NEAREST, false},
        {"true", OS64_DOM_ALIGN_START, OS64_DOM_ALIGN_NEAREST, false},
        {"{}", OS64_DOM_ALIGN_START, OS64_DOM_ALIGN_NEAREST, false},
        {"null", OS64_DOM_ALIGN_START, OS64_DOM_ALIGN_NEAREST, false},
        {"undefined", OS64_DOM_ALIGN_START, OS64_DOM_ALIGN_NEAREST, false},
        {"'x'", OS64_DOM_ALIGN_START, OS64_DOM_ALIGN_NEAREST, false},
        {"1", OS64_DOM_ALIGN_START, OS64_DOM_ALIGN_NEAREST, false},
        {"false", OS64_DOM_ALIGN_END, OS64_DOM_ALIGN_NEAREST, false},
        {"0", OS64_DOM_ALIGN_END, OS64_DOM_ALIGN_NEAREST, false},
        {"{block:'center',inline:'end'}", OS64_DOM_ALIGN_CENTER, OS64_DOM_ALIGN_END, false},
        {"{block:'nearest',inline:'start',behavior:'smooth'}", OS64_DOM_ALIGN_NEAREST, OS64_DOM_ALIGN_START, false},
        {"{block:'end',container:'nearest'}", OS64_DOM_ALIGN_END, OS64_DOM_ALIGN_NEAREST, true},
    };
    for (size_t i = 0; i < sizeof(kArgs) / sizeof(kArgs[0]); i++) {
        char script[160];
        snprintf(script, sizeof(script), "document.getElementById('one').scrollIntoView(%s);", kArgs[i].arg);
        unsigned before = r.reveals;
        dom_script(&f, script, "members: a scrollIntoView call");
        bool right = r.reveals == before + 1 && r.how.block == kArgs[i].block &&
                     r.how.inline_axis == kArgs[i].inline_axis && r.how.nearest == kArgs[i].nearest &&
                     r.element == native_id(f.document->document, "one");
        if (!right) fprintf(stderr, "members: scrollIntoView(%s) gave %u %u %d\n", kArgs[i].arg, r.how.block,
                            r.how.inline_axis, r.how.nearest);
        check(right, "members: scrollIntoView converts its argument as WebIDL's union");
    }
    check(os64_dom_view_owed(f.binding), "members: a call owes a view step");
    while (reveal_step(&f)) {}
    check(!os64_dom_view_owed(f.binding), "members: the step pays what the calls owed");
    /* A target outside the window's tree (detached, or an element of a
     * document of its own) asks the host for no scroll; a connected element with
     * no box is asked about, since knowing it has none takes the layout.
     * Each promise settles at the step. */
    unsigned asked = r.reveals, owed = r.steps_owed;
    dom_script(&f, "globalThis.gone=[];document.createElement('div').scrollIntoView().then(()=>gone.push('detached'));"
               "document.implementation.createHTMLDocument('x').body.scrollIntoView()"
               ".then(()=>gone.push('own document'));var n=document.createElement('div');n.id='none';"
               "n.style.display='none';document.body.appendChild(n);n.scrollIntoView().then(()=>gone.push('no box'));",
               "members: scrollIntoView outside the window's tree");
    check(r.reveals == asked + 1 && r.element == native_id(f.document->document, "none"),
          "members: a target outside the window's tree asks no scroll, a connected one with no box is asked");
    check(os64_dom_view_owed(f.binding), "members: and every promise waits for the step");
    check(r.steps_owed == owed + 3, "members: each promise kept tells the host a step is owed, whatever its target");
    dom_script(&f, MEMBERS_ASSERT "assert(gone.join()==='',gone.join());", "members: pending until the step");
    while (reveal_step(&f)) {}
    dom_script(&f, MEMBERS_ASSERT "assert(gone.join()==='detached,own document,no box',gone.join());"
               "document.getElementById('none').remove();", "members: all settled at the step");
    /* A failure making the scroll rejects: scrollIntoView never throws a
     * catchable error. */
    r.unlaid = true;
    owed = r.steps_owed;
    dom_script(&f, MEMBERS_ASSERT "globalThis.unlaid=[];var p=document.body.scrollIntoView();"
               "assert(p instanceof Promise,'a promise, not a throw');p.then(()=>unlaid.push('resolved'),e=>unlaid.push(e.name));",
               "members: no layout to be had");
    r.unlaid = false;
    check(r.steps_owed == owed, "members: a rejected promise owes no step");
    dom_script(&f, MEMBERS_ASSERT "assert(unlaid.join()==='InvalidStateError',unlaid.join());",
               "members: no layout to be had rejects with InvalidStateError");
    while (reveal_step(&f)) {}
    /* The dictionary's members, read in its order; a bad enum is a rejected
     * promise, and nothing is revealed or kept. */
    unsigned before = r.reveals;
    dom_script(&f, MEMBERS_ASSERT
        "var order=[],init=new Proxy({},{get(t,k){if(typeof k==='string')order.push(k)}});"
        "document.body.scrollIntoView(init);assert(order.join()==='behavior,block,container,inline',order.join());"
        "globalThis.bad=[];for(const o of [{block:'bogus'},{inline:'bogus'},{behavior:'bogus'},{container:'bogus'}]){"
        "var q=document.body.scrollIntoView(o);assert(q instanceof Promise,'a promise, not a throw');"
        "q.then(()=>bad.push('resolved'),e=>bad.push(e.name));}",
        "members: scrollIntoView's dictionary");
    check(r.reveals == before + 1, "members: a bad enum reveals nothing");
    dom_script(&f, MEMBERS_ASSERT "assert(bad.join()==='TypeError,TypeError,TypeError,TypeError',bad.join());",
               "members: a bad enum rejects");
    while (reveal_step(&f)) {}
    /* The promise waits for the step: after microtasks and tasks of its
     * own, it is still pending; two calls settle at one step, in order. */
    dom_script(&f, "globalThis.order=[];document.body.scrollIntoView().then(()=>order.push(1));"
               "document.getElementById('one').scrollIntoView(false).then(()=>order.push(2));"
               "Promise.resolve().then(()=>order.push('micro'));", "members: two calls");
    dom_script(&f, MEMBERS_ASSERT "assert(order.join()==='micro',order.join());", "members: pending after a task");
    check(os64_dom_view_owed(f.binding), "members: two calls owe a step");
    check(reveal_step(&f), "members: the step settles them as a task");
    dom_script(&f, MEMBERS_ASSERT "assert(order.join()==='micro,1,2',order.join());", "members: both settled in order");
    check(!reveal_step(&f) && !os64_dom_view_owed(f.binding), "members: nothing is owed after");
    /* A scroll the view made is told before the promises settle. */
    r.view.view.scroll_y = 300;
    dom_script(&f, "globalThis.seen=[];window.onscroll=()=>seen.push('scroll');"
               "document.body.scrollIntoView().then(()=>seen.push('settled'));", "members: a scroll then a promise");
    while (reveal_step(&f)) {}
    dom_script(&f, MEMBERS_ASSERT "assert(seen.join()==='scroll,settled',seen.join());window.onscroll=null;",
               "members: the scroll event comes first");
    /* A page's then getter on Object.prototype runs inside a resolution:
     * its own call waits for the next step. */
    dom_script(&f, "globalThis.again=0;Object.defineProperty(Object.prototype,'then',{configurable:true,"
               "get(){delete Object.prototype.then;document.body.scrollIntoView().then(()=>again++);return undefined}});"
               "document.body.scrollIntoView();", "members: a then getter");
    check(reveal_step(&f), "members: the first step");
    check(os64_dom_view_owed(f.binding), "members: a call a resolution made waits for the next step");
    while (reveal_step(&f)) {}
    dom_script(&f, MEMBERS_ASSERT "assert(again===1,'settled at the next step');", "members: the next step");
    /* A provider with no reveal: the view alone, to the element's
     * rectangle (1.25,-3.5 by the mouse fixture's 40x40). */
    MouseGeometry geometry = {.boxes = {{"one", 1.25, -3.5, 0, 0, 0, true}}};
    os64_dom_set_geometry(f.binding, mouse_geometry, &geometry);
    provider.reveal = NULL;
    os64_dom_set_view(f.binding, &provider);
    while (reveal_step(&f)) {}
    r.view.view.scroll_x = 0;
    r.view.view.scroll_y = 300;
    unsigned scrolls = r.view.scrolls;
    dom_script(&f, "document.getElementById('one').scrollIntoView({block:'end',inline:'start'});",
               "members: no reveal");
    check(r.view.scrolls == scrolls + 1 && r.view.asked_x == 1.25 && r.view.asked_y == 300 - 3.5 + 40 - 457,
          "members: with no reveal the view alone shows the rectangle");
    check(os64_dom_view_owed(f.binding), "members: and the promise waits for the step");
    os64_dom_set_geometry(f.binding, NULL, NULL);
    /* Torn down with promises owed: let go unsettled, nothing leaks. */
    provider.reveal = fake_reveal;
    os64_dom_set_view(f.binding, &provider);
    dom_script(&f, "for(let i=0;i<3;i++)document.body.scrollIntoView().then(()=>{throw Error('settled')});",
               "members: owed at close");
    fixture_free(&f);

    /* A dictionary getter the budget stops: the stop stays uncatchable and
     * the call throws it, so the statement after never runs; taken as a
     * rejection it would be a value the page goes on past. */
    DomFixture stop = fixture_new(NULL);
    if (!fixture_ready(&stop)) return;
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_context(stop.runtime, OS64_JS_ABI_ID, &outcome);
    dom_clock_step = 600000;
    const char *source = "globalThis.after='before';document.body.scrollIntoView({get block(){for(;;){}}});"
                         "globalThis.after='ran';";
    check(os64_js_run(stop.runtime, source, strlen(source), "reveal-overrun", &outcome) == OS64_JS_LIMIT,
          "members: a getter past the budget is the run's limit");
    dom_clock_step = 0;
    if (ctx != NULL) {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue value = JS_GetPropertyStr(ctx, global, "after");
        const char *after = JS_ToCString(ctx, value);
        JS_FreeValue(ctx, value);
        check(after != NULL && !strcmp(after, "before"),
              "members: scrollIntoView throws the budget's stop, never rejects with it");
        JS_FreeCString(ctx, after);
        JS_FreeValue(ctx, global);
    }
    check(ctx != NULL, "members: the overrun's context");
    fixture_free(&stop);

    /* With the switch off there is no scrollIntoView. */
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = false;
    DomFixture classic = fixture_new(&options);
    if (!fixture_ready(&classic)) return;
    dom_script(&classic, MEMBERS_ASSERT "assert(!('scrollIntoView' in document.body));", "members: classic");
    fixture_free(&classic);
}
