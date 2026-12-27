/* THE NUMBERS A MOUSE EVENT CARRIES (MEMBERS.md § The numbers a mouse
 * event carries; slice 4a's design state § 3.4): offsetX and offsetY from
 * the target's padding edge, layerX and layerY from the layer origin the
 * provider finds, each asked at its read; movementX and movementY, a move's
 * screen distance from the last sample; a click no pointer placed, and
 * the inputType and repeat a host event carries. The boxes are Chrome 159's
 * (`s4a-mouse`): #box at 50,40 with border 3, the layer origin itself, and
 * its static child #inner at 71,63 with no border. Screen positions are
 * the client's plus 1000, so a number from the wrong one shows. */

typedef struct { const char *id; double x, y; int32_t border, layer_x, layer_y; bool boxed; } MouseBox;
typedef struct {
    MouseBox boxes[2];
    unsigned calls, needs[OS64_DOM_NEED_LAYER + 1];
} MouseGeometry;

static bool mouse_geometry(void *opaque, const os64_html_node_t *node, os64_dom_geometry_t *out)
{
    MouseGeometry *g = opaque;
    os64_dom_geometry_need_t need = out->need;
    g->calls++;
    if ((unsigned)need <= OS64_DOM_NEED_LAYER) g->needs[need]++;
    *out = (os64_dom_geometry_t){.need = need};
    const os64_html_attr_t *id = os64_html_attr(node, "id");
    for (size_t i = 0; id != NULL && i < sizeof(g->boxes) / sizeof(g->boxes[0]); i++) {
        const MouseBox *b = &g->boxes[i];
        if (b->id == NULL || strcmp(id->value, b->id) != 0) continue;
        out->x = b->x;
        out->y = b->y;
        out->width = out->height = 40;
        out->border_left = out->border_top = b->border;
        out->boxed = b->boxed;
        if (need == OS64_DOM_NEED_LAYER) {
            out->layer_x = b->layer_x;
            out->layer_y = b->layer_y;
        }
    }
    return true;
}

/* A sample at client x,y with the view scrolled down by `scroll_y`. */
static void mouse_send_scrolled(DomFixture *f, const char *id, os64_dom_pointer_action_t action, double x, double y,
                                unsigned buttons, double scroll_y)
{
    bool press = action == OS64_DOM_POINTER_DOWN || action == OS64_DOM_POINTER_UP;
    os64_dom_pointer_sample_t sample = {.action = action, .hit = id ? native_id(f->document->document, id) : NULL,
        .event = {.screen_x = x + 1000, .screen_y = y + 1000, .client_x = x, .client_y = y, .page_x = x,
                  .page_y = y + scroll_y, .page_coordinates = true, .button = press ? 0 : -1, .buttons = buttons}};
    os64_js_outcome_t out;
    check(os64_dom_pointer_dispatch(f->binding, &sample, NULL, NULL, NULL, &out) == OS64_JS_OK,
          "members: a mouse sample is dispatched");
}

static void mouse_send(DomFixture *f, const char *id, os64_dom_pointer_action_t action, double x, double y,
                       unsigned buttons)
{
    mouse_send_scrolled(f, id, action, x, y, buttons, 0);
}

static void mouse_view_scrolled(void *opaque, os64_dom_view_t *out)
{
    (void)opaque;
    *out = (os64_dom_view_t){.width = 800, .height = 600, .outer_width = 800, .outer_height = 600, .scroll_y = 700};
}

/* A host event at `id`, read back by the page's listeners. */
static void mouse_host_event(DomFixture *f, const char *id, os64_dom_event_t ev)
{
    bool prevented = false;
    os64_js_outcome_t out;
    check(os64_dom_dispatch(f->binding, native_id(f->document->document, id), &ev, &prevented, &out) == OS64_JS_OK,
          "members: a host event is dispatched");
}

/* A CLICK WITH NO POSITION (kit frames-f3/click T5_STATE.md § 1f, Chrome
 * 159's rows): element.click()'s and a key's click from the host read
 * client and screen 0, page the view's scroll, offset 0, and layer from the
 * client point as any other. A label's click forwarded to its control is
 * not one: it keeps the label's click's place and is measured. The flag is
 * the event's: the next host click is placed and measured again. */
static void members_mouse_positionless(DomFixture *f)
{
    os64_dom_view_provider_t view = {.read = mouse_view_scrolled};
    os64_dom_set_view(f->binding, &view);
    dom_script(f, MEMBERS_ASSERT
        "document.body.innerHTML='<label id=lab for=inner>L</label><div id=box><input id=inner></div>';"
        "globalThis.said=[];globalThis.C=e=>said.push([e.target.id,e.isTrusted,e.clientX,e.clientY,e.screenX,e.screenY,"
        "e.pageX,e.pageY,e.offsetX,e.offsetY,e.layerX,e.layerY].join(' '));document.addEventListener('click',C);"
        "document.getElementById('box').click();"
        "assert(said.join('|')==='box false 0 0 0 0 0 700 0 0 -50 -40',said.join('|'));said=[];"
        "document.getElementById('lab').click();"
        /* the label has no box here: its layer is its page position */
        "assert(said.join('|')==='lab false 0 0 0 0 0 700 0 0 0 700|inner false 0 0 0 0 0 700 -71 -63 -50 -40',"
        "said.join('|'));said=[];",
        "members: click() is positionless, a label's forwarded click is measured");
    os64_dom_event_t keyed = {.type = "click", .bubbles = true, .cancelable = true, .kind = OS64_DOM_EVENT_POINTER,
                              .page_coordinates = true, .page_y = 700, .positionless = true, .button = 0,
                              .pointer_id = -1, .pointer_type = ""};
    mouse_host_event(f, "inner", keyed);
    os64_dom_event_t placed = {.type = "click", .bubbles = true, .cancelable = true, .kind = OS64_DOM_EVENT_POINTER,
                               .client_x = 77, .client_y = 71, .screen_x = 1077, .screen_y = 1071,
                               .page_coordinates = true, .page_x = 77, .page_y = 771, .detail = 1, .button = 0,
                               .pointer_id = 1, .pointer_type = "mouse", .is_primary = true};
    mouse_host_event(f, "inner", placed);
    dom_script(f, MEMBERS_ASSERT
        "assert(said.join('|')==='inner true 0 0 0 0 0 700 0 0 -50 -40|inner true 77 71 1077 1071 77 771 6 8 27 31',"
        "said.join('|'));document.removeEventListener('click',C);",
        "members: a key's host click is positionless, and the person's click after it is placed");
    dom_script(f, "globalThis.ins=[];document.addEventListener('beforeinput',e=>ins.push(e.inputType+':'+e.data+':'+"
               "e.cancelable));document.addEventListener('input',e=>ins.push(e.inputType+':'+e.data));"
               "globalThis.keys=[];document.addEventListener('keydown',e=>keys.push(e.key+':'+e.repeat+':'+e.which));",
               "members: input and key listeners");
    mouse_host_event(f, "inner", (os64_dom_event_t){.type = "beforeinput", .bubbles = true, .cancelable = true,
                                                     .kind = OS64_DOM_EVENT_INPUT, .input_type = "insertLineBreak"});
    mouse_host_event(f, "inner", (os64_dom_event_t){.type = "input", .bubbles = true, .kind = OS64_DOM_EVENT_INPUT});
    mouse_host_event(f, "inner", (os64_dom_event_t){.type = "keydown", .bubbles = true, .cancelable = true,
                                                     .kind = OS64_DOM_EVENT_KEY, .key = "Enter", .key_code = 13});
    mouse_host_event(f, "inner", (os64_dom_event_t){.type = "keydown", .bubbles = true, .cancelable = true,
                                                     .kind = OS64_DOM_EVENT_KEY, .key = "Enter", .key_code = 13,
                                                     .repeat = true});
    dom_script(f, MEMBERS_ASSERT
        "assert(ins.join('|')==='insertLineBreak:null:true|:null',ins.join('|'));"
        "assert(keys.join('|')==='Enter:false:13|Enter:true:13',keys.join('|'));",
        "members: the host's inputType, and a key's repeat");
    os64_dom_set_view(f->binding, NULL);
}

static void members_mouse_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    MouseGeometry g = {.boxes = {{"box", 50, 40, 3, 50, 40, true}, {"inner", 71, 63, 0, 50, 40, true}}};
    dom_script(&f, MEMBERS_ASSERT
        "var own=k=>Object.getOwnPropertyDescriptor(MouseEvent.prototype,k);"
        "for(const k of ['offsetX','offsetY','layerX','layerY','movementX','movementY']){var d=own(k);"
        "assert(d&&d.get&&!d.set&&d.get.name==='get '+k,k);"
        "throws('TypeError',()=>d.get.call(new Event('x')));"
        "throws('TypeError',()=>d.get.call(new KeyboardEvent('x')));"
        "assert(typeof d.get.call(new WheelEvent('x'))==='number'&&typeof d.get.call(new PointerEvent('x'))==='number',k);}"
        /* constructed, never dispatched: the page position, and the dictionary's movement */
        "var c=new MouseEvent('x',{clientX:70,clientY:60,movementX:5,movementY:-3});"
        "assert(c.offsetX===c.pageX&&c.offsetY===c.pageY&&c.layerX===c.pageX&&c.layerY===c.pageY,'before a dispatch');"
        "assert(c.movementX===5&&c.movementY===-3&&new MouseEvent('x').movementX===0,'the dictionary\\'s movement');"
        "throws('TypeError',()=>new MouseEvent('x',{movementX:NaN}));"
        "document.body.innerHTML='<div id=box><div id=inner></div></div>';"
        /* no provider: the page position, never a throw */
        "c=new MouseEvent('x',{clientX:70,clientY:60});document.getElementById('box').dispatchEvent(c);"
        "assert(c.offsetX===c.pageX&&c.layerY===c.pageY,'no provider');globalThis.c=c;",
        "members: MouseEvent's six, their brand, and an event no box measures");
    os64_dom_set_geometry(f.binding, mouse_geometry, &g);
    unsigned calls = g.calls;
    dom_script(&f, MEMBERS_ASSERT
        "assert(c.offsetX===17&&c.offsetY===17&&c.layerX===20&&c.layerY===20,'a dispatched constructed event');"
        "globalThis.log=[];globalThis.types=['mousemove','pointermove','mousedown','mouseup','click'];"
        "globalThis.L=e=>{log.push([e.type,e.target.id,e.offsetX,e.offsetY,e.layerX,e.layerY,e.movementX,e.movementY].join(' '));"
        "if(e.type==='click')globalThis.late=e;};for(const t of types)document.addEventListener(t,L);",
        "members: a dispatched event measures its target's box");
    check(g.calls == calls + 4 && g.needs[OS64_DOM_NEED_ALL] == 2 && g.needs[OS64_DOM_NEED_LAYER] == 2,
          "members: one geometry read for each offset or layer read");
    mouse_send(&f, "box", OS64_DOM_POINTER_MOVE, 70, 60, 0);
    mouse_send(&f, "box", OS64_DOM_POINTER_MOVE, 74, 57, 0);
    mouse_send(&f, "inner", OS64_DOM_POINTER_MOVE, 75, 70, 0);
    mouse_send(&f, "inner", OS64_DOM_POINTER_DOWN, 77, 71, 1);
    mouse_send(&f, "inner", OS64_DOM_POINTER_UP, 77, 71, 0);
    dom_script(&f, MEMBERS_ASSERT
        "var want=['pointermove box 17 17 20 20 0 0','mousemove box 17 17 20 20 0 0',"
        "'pointermove box 21 14 24 17 4 -3','mousemove box 21 14 24 17 4 -3',"
        "'pointermove inner 4 7 25 30 1 13','mousemove inner 4 7 25 30 1 13',"
        "'mousedown inner 6 8 27 31 0 0','mouseup inner 6 8 27 31 0 0','click inner 6 8 27 31 0 0'];"
        "assert(log.join('|')===want.join('|'),log.join('|'));log=[];",
        "members: offset, layer and movement over a sample sequence, movement a move's alone");
    /* A late read measures the box as it is then. */
    g.boxes[1].x = 81;
    dom_script(&f, MEMBERS_ASSERT "assert(late.offsetX===-4&&late.layerX===27,'the box as it is at the read');",
               "members: a late read asks again");
    g.boxes[1].boxed = false;
    dom_script(&f, MEMBERS_ASSERT
        "assert(late.offsetX===late.pageX&&late.offsetY===late.pageY&&late.layerX===late.pageX,'no box: the page position');",
        "members: a target with no box answers its page position");
    g.boxes[1].boxed = true;
    g.boxes[1].x = 71;
    /* An unheard sample (nobody listens for a hover type: pointer.c's fast
     * path) still moves the last position. */
    dom_script(&f, "log=[];for(const t of types)document.removeEventListener(t,L);", "members: quiet");
    mouse_send(&f, "box", OS64_DOM_POINTER_MOVE, 100, 100, 0);
    dom_script(&f, "document.addEventListener('mousemove',L);", "members: heard again");
    mouse_send(&f, "box", OS64_DOM_POINTER_MOVE, 103, 104, 0);
    dom_script(&f, MEMBERS_ASSERT
        "assert(log.join('|')==='mousemove box 50 61 53 64 3 4',log.join('|'));log=[];",
        "members: movement from the sample before, heard or not");
    /* With the view scrolled 50 the layer is the CLIENT point less the
     * layer's page origin, as Chrome 159 measures it (Codex 937 round 5's
     * capture: at scroll 50 a point 5 below a positioned box's top reads
     * layerY -45): 70 - 40, not the page point's 120 - 40. */
    mouse_send_scrolled(&f, "box", OS64_DOM_POINTER_MOVE, 75, 70, 0, 50);
    dom_script(&f, MEMBERS_ASSERT
        "var said=log.join('|');document.removeEventListener('mousemove',L);"
        "assert(said==='mousemove box 22 27 25 30 -28 -34',said);",
        "members: a scrolled view's layer is the client point less the origin");
    /* THE COST (design state § 4): a listener that reads clientX alone asks
     * the provider nothing, and costs the binding no allocation movement's
     * reads do not; an offset or layer read is one provider call. */
    dom_script(&f, "globalThis.sum=0;document.onmousemove=e=>{sum+=e.clientX;};", "members: a clientX reader");
    const int moves = 200;
    calls = g.calls;
    size_t binding = dom_attempts, engine = attempts;
    for (int i = 0; i < moves; i++) mouse_send(&f, "box", OS64_DOM_POINTER_MOVE, 70 + i % 5, 60, 0);
    size_t binding_plain = dom_attempts - binding, engine_plain = attempts - engine;
    check(g.calls == calls, "members: a move nobody measures asks the provider nothing");
    dom_script(&f, "document.onmousemove=e=>{sum+=e.clientX+e.movementX+e.movementY;};", "members: a movement reader");
    binding = dom_attempts;
    engine = attempts;
    for (int i = 0; i < moves; i++) mouse_send(&f, "box", OS64_DOM_POINTER_MOVE, 70 + i % 5, 60, 0);
    check(g.calls == calls, "members: movement asks the provider nothing");
    check(dom_attempts - binding == binding_plain && attempts - engine == engine_plain,
          "members: reading movement costs no allocation reading clientX does not");
    if (getenv("MEMBERS_PRINT"))
        printf("MEMBERS mouse: %d moves, binding allocations %zu, engine %zu\n", moves, binding_plain, engine_plain);
    dom_script(&f, "document.onmousemove=e=>{sum+=e.offsetX;};", "members: an offset reader");
    unsigned all = g.needs[OS64_DOM_NEED_ALL], layer = g.needs[OS64_DOM_NEED_LAYER];
    for (int i = 0; i < moves; i++) mouse_send(&f, "inner", OS64_DOM_POINTER_MOVE, 75, 70 + i % 3, 0);
    check(g.needs[OS64_DOM_NEED_ALL] - all == (unsigned)moves, "members: one geometry read an offsetX read");
    dom_script(&f, "document.onmousemove=e=>{sum+=e.layerX;};", "members: a layer reader");
    for (int i = 0; i < moves; i++) mouse_send(&f, "inner", OS64_DOM_POINTER_MOVE, 75, 70 + i % 3, 0);
    check(g.needs[OS64_DOM_NEED_LAYER] - layer == (unsigned)moves,
          "members: one geometry read a layerX read, whatever the depth");
    members_mouse_positionless(&f);
    os64_dom_set_geometry(f.binding, NULL, NULL);
    fixture_free(&f);

    /* A new binding starts with no last position. */
    DomFixture n = fixture_new(NULL);
    if (!fixture_ready(&n)) return;
    dom_script(&n, "document.body.innerHTML='<div id=box></div>';globalThis.m=[];"
               "document.onmousemove=e=>m.push(e.movementX+','+e.movementY);", "members: a second binding");
    mouse_send(&n, "box", OS64_DOM_POINTER_MOVE, 5, 5, 0);
    mouse_send(&n, "box", OS64_DOM_POINTER_MOVE, 10, 10, 0);
    dom_script(&n, MEMBERS_ASSERT "assert(m.join('|')==='0,0|5,5',m.join('|'));",
               "members: a binding's first move has no movement");
    fixture_free(&n);
}
