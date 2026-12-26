#define POINTER_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}"
#include <dom/pointer.h>

static void pointer_send(DomFixture *f, const char *id, os64_dom_pointer_action_t action,
                          int button, unsigned buttons)
{
    os64_dom_pointer_sample_t sample = {.action = action,
        .hit = id ? native_id(f->document->document, id) : NULL,
        .event = {.client_x = 10.0/3, .client_y = 20.0/3, .page_x = 16.5, .page_y = 20.5,
                  .page_coordinates = true, .button = button, .buttons = buttons}};
    os64_js_outcome_t out;
    os64_js_status_t status=os64_dom_pointer_dispatch(f->binding, &sample, NULL, NULL, NULL, &out);
    if (status!=OS64_JS_OK) fprintf(stderr,"pointer packet %d %s buttons=%u: status=%d %s\n",action,id?id:"null",buttons,status,out.message);
    check(status == OS64_JS_OK, "pointer: native packet completes");
}
static void pointer_capture_callbacks(void)
{
    for (int mode = 0; mode < 5; mode++) {
        DomFixture f = fixture_new(NULL);
        if (!fixture_ready(&f)) return;
        dom_script(&f, POINTER_ASSERT
            "document.body.innerHTML='<div id=a></div><div id=b></div><div id=c></div>';"
            "var a=document.getElementById('a'),b=document.getElementById('b'),c=document.getElementById('c'),log=[];"
            "for(let t of ['gotpointercapture','lostpointercapture','pointermove'])"
            "document.addEventListener(t,e=>log.push(t+':'+(e.target.id||'doc')));"
            "a.onpointerdown=()=>a.setPointerCapture(1);",
            "pointer: capture-listener fixture");
        const char *listeners[] = {
            "a.ongotpointercapture=()=>{a.releasePointerCapture(1);assert(!a.hasPointerCapture(1))};",
            "a.ongotpointercapture=()=>{b.setPointerCapture(1);assert(b.hasPointerCapture(1))};",
            "a.onlostpointercapture=()=>c.setPointerCapture(1);",
            "a.ongotpointercapture=()=>a.remove();",
            "a.onlostpointercapture=()=>b.remove();"
        };
        dom_script(&f, listeners[mode], "pointer: capture callback installed");
        pointer_send(&f, "a", OS64_DOM_POINTER_DOWN, 0, 1);
        pointer_send(&f, "b", OS64_DOM_POINTER_MOVE, -1, 1);
        if (mode == 2 || mode == 4) {
            dom_script(&f, "log=[];b.setPointerCapture(1);", "pointer: explicit pending transfer");
            pointer_send(&f, "c", OS64_DOM_POINTER_MOVE, -1, 1);
        }
        const char *first[] = {
            "assert(log.join()==='gotpointercapture:a,pointermove:a',log.join());",
            "assert(log.join()==='gotpointercapture:a,pointermove:a',log.join());",
            "assert(log.join()==='lostpointercapture:a,gotpointercapture:b,pointermove:b',log.join());",
            "assert(log.join()==='gotpointercapture:a,pointermove:doc',log.join());",
            "assert(log.join()==='lostpointercapture:a,pointermove:c',log.join());"
        };
        dom_script(&f, first[mode], "pointer: in-flight capture transition survives callback mutation");
        dom_script(&f, "log=[];", "pointer: clear transition log");
        pointer_send(&f, "c", OS64_DOM_POINTER_MOVE, -1, 1);
        const char *next[] = {
            "assert(log.join()==='lostpointercapture:a,pointermove:c',log.join());",
            "assert(log.join()==='lostpointercapture:a,gotpointercapture:b,pointermove:b',log.join());",
            "assert(log.join()==='lostpointercapture:b,gotpointercapture:c,pointermove:c',log.join());",
            "assert(log.join()==='lostpointercapture:doc,pointermove:c',log.join());",
            "assert(log.join()==='pointermove:c',log.join());"
        };
        dom_script(&f, next[mode], "pointer: callback request is processed on the next packet");
        pointer_send(&f, "c", OS64_DOM_POINTER_UP, 0, 0);
        fixture_free(&f);
    }
}
/* A cancel is no input the person made (CLOCKS.md § 4): its pointercancel
 * is stamped as it is made, 5 ms after the press on p2b's clock, not at the
 * instant the host carried on the press. */
static void pointer_cancel_clock(void)
{
    os64_dom_options_t options = p2b_options("https://example.test/pointer");
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    p2b_advance(1000);
    dom_script(&f, POINTER_ASSERT
        "document.body.innerHTML='<div id=a></div>';globalThis.s={};"
        "for(let n of ['pointerdown','pointercancel'])document.addEventListener(n,e=>{s[n]=e.timeStamp});",
        "pointer clock: listeners");
    os64_dom_pointer_sample_t sample = {.action = OS64_DOM_POINTER_DOWN, .hit = native_id(f.document->document, "a"),
        .event = {.page_coordinates = true, .button = 0, .buttons = 1, .at_us = p2b_us}};
    os64_js_outcome_t out;
    check(os64_dom_pointer_dispatch(f.binding, &sample, NULL, NULL, NULL, &out) == OS64_JS_OK, "pointer clock: the press");
    p2b_advance(5);
    sample.action = OS64_DOM_POINTER_CANCEL;
    check(os64_dom_pointer_dispatch(f.binding, &sample, NULL, NULL, NULL, &out) == OS64_JS_OK, "pointer clock: the cancel");
    dom_script(&f, POINTER_ASSERT
        "assert(s.pointerdown>0&&s.pointercancel>s.pointerdown,JSON.stringify(s));",
        "pointer clock: a cancel is stamped as it is made");
    fixture_free(&f);
}
/* A coalesced sample made after its move is stamped with the move's time,
 * not with the instant the page first asked for it (ITEM8_STATE.md, S10). */
static void pointer_coalesce_clock(void)
{
    os64_dom_options_t options = p2b_options("https://example.test/pointer");
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    p2b_advance(1000);
    dom_script(&f, POINTER_ASSERT
        "document.body.innerHTML='<div id=a></div>';globalThis.kept=null;"
        "document.addEventListener('pointermove',e=>{kept=e});",
        "pointer clock: a move's listener");
    os64_dom_pointer_sample_t sample = {.action = OS64_DOM_POINTER_MOVE, .hit = native_id(f.document->document, "a"),
        .event = {.page_coordinates = true, .button = -1, .at_us = p2b_us}};
    os64_js_outcome_t out;
    check(os64_dom_pointer_dispatch(f.binding, &sample, NULL, NULL, NULL, &out) == OS64_JS_OK, "pointer clock: the move");
    p2b_advance(7);
    dom_script(&f, POINTER_ASSERT
        "const c=kept.getCoalescedEvents()[0];"
        "assert(kept.timeStamp>0&&c.timeStamp===kept.timeStamp,kept.timeStamp+' '+c.timeStamp);",
        "pointer clock: a sample asked for later carries its move's time");
    fixture_free(&f);
}
/* CLICK-2's rows (kit frames-f3/click CLICK2_STATE.md, Chrome 159's c2
 * capture): the document in a chain from and to nothing (B1, B2), a press's
 * boundary button (B4), the over owed after a removal (B6), no boundary
 * event at a node a listener took out (B7), a disabled control's press
 * (B13) and pointerrawupdate (B14). */
static char pointer_defaults[256];
static bool pointer_record_default(void *opaque, const os64_html_node_t *node, const os64_dom_event_t *event,
                                   bool prevented)
{
    (void)opaque; (void)node; (void)prevented;
    size_t used = strlen(pointer_defaults);
    snprintf(pointer_defaults + used, sizeof(pointer_defaults) - used, "%s%s", used ? "," : "", event->type);
    return true;
}
/* pointer_send with the recording default; *ran says whether a task ran. */
static void pointer_send_ran(DomFixture *f, const char *id, os64_dom_pointer_action_t action, int button,
                             unsigned buttons, bool *ran)
{
    os64_dom_pointer_sample_t sample = {.action = action,
        .hit = id ? native_id(f->document->document, id) : NULL,
        .event = {.page_coordinates = true, .button = button, .buttons = buttons}};
    os64_js_outcome_t out;
    check(os64_dom_pointer_dispatch(f->binding, &sample, pointer_record_default, NULL, ran, &out) == OS64_JS_OK,
          "pointer: native packet completes");
}
#define POINTER_LOG \
    "var log=[];function n(t){return !t?'null':t===document?'doc':t.id||t.localName}" \
    "for(let t of ['pointerover','pointerout','pointerenter','pointerleave','mouseover','mouseout','mouseenter'," \
    "'mouseleave'])document.addEventListener(t,e=>log.push(t+':'+n(e.target)+'<'+n(e.relatedTarget)),true);"
static void pointer_click2_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, POINTER_ASSERT POINTER_LOG
        "document.body.innerHTML='<div id=a></div><div id=b></div><div id=w><div id=r></div></div>"
        "<div id=orw><div id=oa></div><div id=ob></div></div><div id=sw><div id=sa></div><div id=sb></div></div>';",
        "pointer c2: setup");
    pointer_send_ran(&f, "a", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerover:a<null,pointerenter:doc<null,pointerenter:html<null,pointerenter:body<null,"
        "pointerenter:a<null,mouseover:a<null,mouseenter:doc<null,mouseenter:html<null,mouseenter:body<null,"
        "mouseenter:a<null','into the page: '+log.join());log=[];",
        "pointer c2: entering the page enters the document, outermost first (B1)");
    pointer_send_ran(&f, "b", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerout:a<b,pointerleave:a<b,pointerover:b<a,pointerenter:b<a,"
        "mouseout:a<b,mouseleave:a<b,mouseover:b<a,mouseenter:b<a','within: '+log.join());log=[];",
        "pointer c2: a move within the page sends nothing at the document");
    pointer_send_ran(&f, NULL, OS64_DOM_POINTER_BOUNDARY, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerout:b<null,pointerleave:b<null,pointerleave:body<null,pointerleave:html<null,"
        "pointerleave:doc<null,mouseout:b<null,mouseleave:b<null,mouseleave:body<null,mouseleave:html<null,"
        "mouseleave:doc<null','out of the page: '+log.join());log=[];"
        "globalThis.btn=[];for(let t of ['pointerover','mouseover','pointerenter','mouseenter'])"
        "document.addEventListener(t,e=>{if(e.target===a)btn.push(t+' '+e.button+' '+e.which+' '+e.buttons)},true);",
        "pointer c2: leaving the page leaves the document, last (B2)");
    pointer_send_ran(&f, "a", OS64_DOM_POINTER_DOWN, 0, 1, NULL);
    pointer_send_ran(&f, "a", OS64_DOM_POINTER_UP, 0, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(btn.join()==='pointerover 0 1 1,pointerenter 0 1 1,mouseover 0 1 1,mouseenter 0 1 1',"
        "'a press arriving: '+btn.join());btn=[];",
        "pointer c2: a press's boundary events report its button in both families (B4)");
    pointer_send_ran(&f, "r", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, "log=[];document.getElementById('r').remove();", "pointer c2: the hovered element removed");
    pointer_send_ran(&f, "w", OS64_DOM_POINTER_BOUNDARY, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerover:w<w,mouseover:w<w','owed: '+log.join());log=[];",
        "pointer c2: the over owed after a removal names the fallback as related (B6)");
    pointer_send_ran(&f, "oa", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, "log=[];var oa=document.getElementById('oa');"
        "oa.onmouseout=()=>{oa.onmouseout=null;document.getElementById('orw').remove()};",
        "pointer c2: a mouseout listener removes the common ancestor");
    pointer_send_ran(&f, "ob", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerout:oa<ob,pointerleave:oa<ob,pointerover:ob<oa,pointerenter:ob<oa,mouseout:oa<ob',"
        "'detached: '+log.join());log=[];",
        "pointer c2: no boundary event at a node a listener took out (B7)");
    dom_script(&f, "document.body.id='bd';", "pointer c2: the body named");
    pointer_send_ran(&f, "bd", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerover:bd<bd,mouseover:bd<bd','after the removal: '+log.join());log=[];",
        "pointer c2: the next move owes the fallback its over, in both families");
    pointer_send_ran(&f, "sa", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    /* sa's own mouseleave listener hears what a document listener cannot:
     * an event sent at a node out of the document. */
    dom_script(&f, "log=[];var sa=document.getElementById('sa');sa.onmouseout=()=>{sa.onmouseout=null;sa.remove()};"
        "sa.onmouseleave=()=>log.push('sa heard its own mouseleave');",
        "pointer c2: a mouseout listener removes the element left");
    pointer_send_ran(&f, "sb", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerout:sa<sb,pointerleave:sa<sb,pointerover:sb<sa,pointerenter:sb<sa,"
        "mouseout:sa<sb,mouseover:sb<sa,mouseenter:sb<sa','the left one removed: '+log.join());log=[];",
        "pointer c2: the element left, removed by its mouseout, hears no leave");
    pointer_send_ran(&f, "sb", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT "assert(log.join()==='','nothing owed: '+log.join());",
        "pointer c2: a removal the walk left behind owes no over");
    /* B14: a move's pointerrawupdate, first, at the hit or the capture
     * target; and the cost: a move makes its event only when heard. */
    dom_script(&f, POINTER_ASSERT
        "assert('onpointerrawupdate' in window&&HTMLElement.prototype.hasOwnProperty('onpointerrawupdate'),"
        "'a secure page has the handler');"
        "globalThis.raw=e=>log.push('raw:'+n(e.target)+' '+e.button+' '+e.buttons+' '+e.cancelable+' '+e.bubbles+' '+"
        "(e instanceof PointerEvent));document.addEventListener('pointerrawupdate',raw);"
        "document.onpointermove=e=>log.push('move:'+n(e.target));"
        "document.ongotpointercapture=e=>log.push('got:'+n(e.target));"
        "document.onlostpointercapture=e=>log.push('lost:'+n(e.target));",
        "pointer c2: rawupdate listener");
    pointer_send_ran(&f, "a", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log[0]==='raw:a -1 0 false true true'&&log[1]==='pointerout:sb<a'&&log[log.length-1]==='move:a',"
        "'raw first: '+log.join());log=[];document.getElementById('a').onpointerdown=e=>e.target.setPointerCapture(1);",
        "pointer c2: pointerrawupdate comes before the move's boundary events (B14)");
    pointer_send_ran(&f, "a", OS64_DOM_POINTER_DOWN, 0, 1, NULL);
    dom_script(&f, "log=[];", "pointer c2: capture pending");
    pointer_send_ran(&f, "b", OS64_DOM_POINTER_MOVE, -1, 1, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log[0]==='raw:a -1 1 false true true'&&log[1]==='got:a'&&log.indexOf('move:a')>1,"
        "'at the pending capture target, before capture changes hands: '+log.join());log=[];",
        "pointer c2: the move after a capture is asked sends pointerrawupdate to its target (B14)");
    pointer_send_ran(&f, "b", OS64_DOM_POINTER_MOVE, -1, 1, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='raw:a -1 1 false true true,move:a','at the capture target: '+log.join());log=[];"
        "document.getElementById('a').releasePointerCapture(1);",
        "pointer c2: a captured move's pointerrawupdate is at the capture target");
    pointer_send_ran(&f, "b", OS64_DOM_POINTER_MOVE, -1, 1, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log[0]==='raw:b -1 1 false true true'&&log[1]==='lost:a'&&log[log.length-1]==='move:b',"
        "'a release asked: '+log.join());log=[];",
        "pointer c2: the move after a release is asked sends pointerrawupdate to the hit, before the lost (B14)");
    pointer_send_ran(&f, "b", OS64_DOM_POINTER_UP, 0, 0, NULL);
    pointer_send_ran(&f, "b", OS64_DOM_POINTER_DOWN, 0, 1, NULL);
    pointer_send_ran(&f, "b", OS64_DOM_POINTER_UP, 0, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(!log.some(x=>x.startsWith('raw:')),'a press and a release send none: '+log.join());log=[];",
        "pointer c2: only a move sends pointerrawupdate");
    size_t heard[3];
    for (int i = 0; i < 3; i++) {
        if (i == 1) dom_script(&f, "document.removeEventListener('pointerrawupdate',raw);", "pointer c2: unheard");
        if (i == 2) dom_script(&f, "document.addEventListener('pointerrawupdate',raw);", "pointer c2: heard again");
        pointer_send_ran(&f, "b", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
        size_t before = dom_attempts;
        pointer_send_ran(&f, "b", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
        heard[i] = dom_attempts - before;
    }
    check(heard[1] < heard[0] && heard[2] == heard[0],
          "pointer c2: an unheard pointerrawupdate makes nothing a move must allocate");
    if (!(heard[1] < heard[0] && heard[2] == heard[0]))
        fprintf(stderr, "pointer c2: allocations a move, heard %zu, unheard %zu, heard again %zu\n",
                heard[0], heard[1], heard[2]);
    fixture_free(&f);
    /* A listener takes the element under the pointer out in the middle of a
     * move (Chrome 159: kit frames-f3/click reports/chrome-c2r-20261225-130415).
     * Its own pointerover removing it: the mouse walk, made after, goes to the
     * removed node, so it leaves up to the document and enters nothing, and
     * no move is sent to it; the next move owes the pointer family's over at
     * the ancestor the walk kept, and the mouse family enters from nothing.
     * (Chrome's mouseover there names the removed node as related: DEBTS.) A
     * pointerrawupdate listener removing it: the move goes on at its parent. */
    f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, POINTER_ASSERT POINTER_LOG
        "document.body.innerHTML='<div id=ow><div id=ra></div><div id=rb></div></div>"
        "<div id=rw><div id=rc></div><div id=rd></div></div>';"
        "var rb=document.getElementById('rb'),rd=document.getElementById('rd'),armed=false;"
        "rb.addEventListener('pointerover',()=>rb.remove());"
        "rb.onpointermove=()=>log.push('pm:rb');rb.onmousemove=()=>log.push('mm:rb');"
        "document.addEventListener('pointerrawupdate',e=>{if(armed&&e.target===rd)rd.remove()});"
        "document.addEventListener('pointermove',e=>log.push('pm:'+n(e.target)),true);"
        "document.addEventListener('mousemove',e=>log.push('mm:'+n(e.target)),true);",
        "pointer c2: removals mid-move");
    pointer_send_ran(&f, "ra", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, "log=[];", "pointer c2: at ra");
    pointer_send_ran(&f, "rb", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerout:ra<rb,pointerleave:ra<rb,pointerover:rb<ra,mouseout:ra<rb,mouseleave:ra<rb,"
        "mouseleave:ow<rb,mouseleave:body<rb,mouseleave:html<rb,mouseleave:doc<rb','over removes: '+log.join());log=[];",
        "pointer c2: a target its pointerover removes gets no mouse boundary event and no move");
    pointer_send_ran(&f, "ow", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerover:ow<ow,mouseover:ow<null,mouseenter:doc<null,mouseenter:html<null,"
        "mouseenter:body<null,mouseenter:ow<null,pm:ow,mm:ow','after: '+log.join());log=[];",
        "pointer c2: the next move owes the pointer's over at the ancestor kept, the mouse's from nothing");
    pointer_send_ran(&f, "rc", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, "log=[];armed=true;", "pointer c2: at rc");
    pointer_send_ran(&f, "rd", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerout:rc<rw,pointerleave:rc<rw,pointerover:rw<rc,mouseout:rc<rw,mouseleave:rc<rw,"
        "mouseover:rw<rc,pm:rw,mm:rw','rawupdate removes: '+log.join());",
        "pointer c2: a hit its pointerrawupdate removes: the move goes on at its parent");
    fixture_free(&f);
    /* An over owed after a removal that nothing heard is not sent to a
     * listener added later. */
    f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "document.body.innerHTML='<div id=w2><div id=r2></div></div>';", "pointer c2: unheard page");
    pointer_send_ran(&f, "r2", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, "document.getElementById('r2').remove();", "pointer c2: unheard removal");
    pointer_send_ran(&f, "w2", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    pointer_send_ran(&f, "w2", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, "globalThis.overs=[];for(let t of ['pointerover','mouseover'])"
        "document.addEventListener(t,e=>overs.push(t));", "pointer c2: a listener comes");
    pointer_send_ran(&f, "w2", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, POINTER_ASSERT "assert(overs.length===0,'stale: '+overs.join());",
        "pointer c2: an over owed and unheard is not sent to a later listener");
    fixture_free(&f);
    /* B13: a disabled control's press. */
    f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, POINTER_ASSERT "function n(t){return t===document?'doc':t.id||t.localName}"
        "document.body.innerHTML='<button id=db disabled><span id=ds>x</span></button>"
        "<fieldset id=fs disabled><legend><button id=lb>l</button></legend><button id=fb>f</button>"
        "<span id=fp>p</span></fieldset><button id=aria aria-disabled=true>a</button>';globalThis.presses=[];"
        "for(let t of ['pointerdown','pointerup','mousedown','mouseup','click','auxclick'])"
        "document.addEventListener(t,e=>presses.push(t+':'+n(e.target)));",
        "pointer c2: disabled controls");
    static const struct { const char *id, *events, *defaults; } kDisabled[] = {
        {"db", "pointerdown:db,pointerup:db", "mousedown,mouseup"},
        {"ds", "pointerdown:ds,pointerup:ds", "mousedown,mouseup"},
        {"fb", "pointerdown:fb,pointerup:fb", "mousedown,mouseup"},
        {"lb", "pointerdown:lb,mousedown:lb,pointerup:lb,mouseup:lb,click:lb", "mousedown,mouseup,click"},
        {"fp", "pointerdown:fp,mousedown:fp,pointerup:fp,mouseup:fp,click:fp", "mousedown,mouseup,click"},
        {"fs", "pointerdown:fs,mousedown:fs,pointerup:fs,mouseup:fs,click:fs", "mousedown,mouseup,click"},
        {"aria", "pointerdown:aria,mousedown:aria,pointerup:aria,mouseup:aria,click:aria", "mousedown,mouseup,click"},
    };
    for (size_t i = 0; i < sizeof(kDisabled) / sizeof(kDisabled[0]); i++) {
        pointer_send_ran(&f, kDisabled[i].id, OS64_DOM_POINTER_MOVE, -1, 0, NULL);
        dom_script(&f, "presses=[];", "pointer c2: clear");
        pointer_defaults[0] = 0;
        pointer_send_ran(&f, kDisabled[i].id, OS64_DOM_POINTER_DOWN, 0, 1, NULL);
        pointer_send_ran(&f, kDisabled[i].id, OS64_DOM_POINTER_UP, 0, 0, NULL);
        char script[256];
        snprintf(script, sizeof(script), POINTER_ASSERT "assert(presses.join()==='%s','%s: '+presses.join());",
                 kDisabled[i].events, kDisabled[i].id);
        dom_script(&f, script, "pointer c2: a disabled control's press is no mouse press (B13)");
        if (strcmp(pointer_defaults, kDisabled[i].defaults) != 0)
            fprintf(stderr, "pointer c2: %s's defaults: %s\n", kDisabled[i].id, pointer_defaults);
        check(strcmp(pointer_defaults, kDisabled[i].defaults) == 0,
              "pointer c2: a disabled press's default runs for its press and release, not its click");
    }
    /* The middle button: no auxclick either, and no default for it. */
    pointer_send_ran(&f, "db", OS64_DOM_POINTER_MOVE, -1, 0, NULL);
    dom_script(&f, "presses=[];", "pointer c2: clear");
    pointer_defaults[0] = 0;
    pointer_send_ran(&f, "db", OS64_DOM_POINTER_DOWN, 1, 4, NULL);
    pointer_send_ran(&f, "db", OS64_DOM_POINTER_UP, 1, 0, NULL);
    dom_script(&f, POINTER_ASSERT "assert(presses.join()==='pointerdown:db,pointerup:db','middle: '+presses.join());",
               "pointer c2: a disabled control's middle press is no mouse press and no auxclick (B13)");
    if (strcmp(pointer_defaults, "mousedown,mouseup") != 0)
        fprintf(stderr, "pointer c2: the middle press's defaults: %s\n", pointer_defaults);
    check(strcmp(pointer_defaults, "mousedown,mouseup") == 0,
          "pointer c2: a disabled middle press's default runs for its press and release, not its auxclick");
    fixture_free(&f);
    /* B14 on a page that is no secure context: no handler, no event, no task. */
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "http://example.test/pointer";
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, POINTER_ASSERT
        "assert(!('onpointerrawupdate' in window)&&!HTMLElement.prototype.hasOwnProperty('onpointerrawupdate'),"
        "'no handler on an insecure page');globalThis.log=[];"
        "document.addEventListener('pointerrawupdate',e=>log.push('raw'));",
        "pointer c2: an insecure page");
    bool ran = true;
    pointer_send_ran(&f, "box", OS64_DOM_POINTER_MOVE, -1, 0, &ran);
    dom_script(&f, POINTER_ASSERT "assert(log.length===0,log.join());", "pointer c2: no pointerrawupdate there");
    check(!ran, "pointer c2: a pointerrawupdate listener on an insecure page opens no task");
    fixture_free(&f);
    f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    pointer_send_ran(&f, "box", OS64_DOM_POINTER_MOVE, -1, 0, &ran);
    check(!ran, "pointer c2: a page listening for nothing opens no task");
    dom_script(&f, "document.addEventListener('pointerrawupdate',()=>{});", "pointer c2: rawupdate alone");
    pointer_send_ran(&f, "one", OS64_DOM_POINTER_MOVE, -1, 0, &ran);
    check(ran, "pointer c2: a pointerrawupdate listener alone is heard on a secure page");
    fixture_free(&f);
}
#undef POINTER_LOG
/* Item 8 (kit frames-f3/click ITEM8_STATE.md, Chrome 159's two captures):
 * InputDeviceCapabilities and sourceCapabilities, getCoalescedEvents and
 * getPredictedEvents. The S rows are that file's. */
#define CAPS_NAME "const cn=e=>e.sourceCapabilities===null?'null':" \
    "(e.sourceCapabilities instanceof InputDeviceCapabilities?'idc':'other');"
static void pointer_caps_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, POINTER_ASSERT
        "function throws(n,f){let e;try{f()}catch(x){e=x}assert(e&&e.name===n,'wanted '+n+', got '+e)}"
        /* The interface. */
        "const I=InputDeviceCapabilities;assert(I.length===0&&typeof I==='function');"
        "throws('TypeError',()=>I());"
        "const d=new I();assert(d.firesTouchEvents===false&&new I({firesTouchEvents:1}).firesTouchEvents===true);"
        "assert(new I(null).firesTouchEvents===false&&new I(undefined).firesTouchEvents===false);"
        "throws('TypeError',()=>new I(5));"
        "assert(Object.prototype.toString.call(d)==='[object InputDeviceCapabilities]'&&JSON.stringify(d)==='{}');"
        "const g=Object.getOwnPropertyDescriptor(I.prototype,'firesTouchEvents');"
        "assert(g.get&&!g.set&&g.enumerable&&g.configurable&&g.get.name==='get firesTouchEvents');"
        "throws('TypeError',()=>g.get.call({}));throws('TypeError',()=>g.get.call(new Event('x')));"
        "assert(I.prototype.constructor===I);"
        "class J extends I{};assert(Object.getPrototypeOf(new J())===J.prototype&&new J().firesTouchEvents===false);"
        /* The member, constructed (S9, S13, S17, S19, S20). */
        "assert(new UIEvent('x').sourceCapabilities===null&&new MouseEvent('x').sourceCapabilities===null);"
        "assert(!('sourceCapabilities' in new Event('x')));"
        "const u=new MouseEvent('x',{sourceCapabilities:d});assert(u.sourceCapabilities===d);"
        "throws('TypeError',()=>new UIEvent('x',{sourceCapabilities:{}}));"
        "assert(new UIEvent('x',{sourceCapabilities:null}).sourceCapabilities===null);"
        "u.initMouseEvent('y');assert(u.sourceCapabilities===null,'initMouseEvent resets');"
        "const k=new KeyboardEvent('x',{sourceCapabilities:d});k.initKeyboardEvent('y');assert(k.sourceCapabilities===null);"
        "const v=new UIEvent('x',{sourceCapabilities:d});v.initUIEvent('y');assert(v.sourceCapabilities===null);"
        "const ui=Object.getOwnPropertyDescriptor(UIEvent.prototype,'sourceCapabilities');"
        "assert(ui.get&&!ui.set&&ui.enumerable&&ui.get.name==='get sourceCapabilities');"
        "throws('TypeError',()=>ui.get.call(new Event('x')));"
        "const keys=Object.getOwnPropertyNames(UIEvent.prototype);"
        "assert(keys.indexOf('sourceCapabilities')===keys.indexOf('detail')+1,'after detail: '+keys);"
        "const sent=new MouseEvent('click',{sourceCapabilities:d});let at;document.body.addEventListener('click',"
        "e=>{at=e.sourceCapabilities},{once:true});document.body.dispatchEvent(sent);assert(at===d,'kept dispatched');"
        /* The init dictionary's reading order (S19). */
        "const order=[];const spy=n=>({get(){order.push(n);return undefined}});"
        "new PointerEvent('x',Object.defineProperties({},{azimuthAngle:spy('az'),coalescedEvents:spy('co'),"
        "pointerId:spy('id'),pointerType:spy('ty'),predictedEvents:spy('pr'),sourceCapabilities:spy('sc'),"
        "detail:spy('de'),view:spy('vi')}));"
        "assert(order.join()==='de,sc,vi,az,co,id,ty,pr','order '+order);"
        /* The lists, constructed (S12, S13, S19). */
        "const p1=new PointerEvent('pointermove'),p2=new PointerEvent('pointermove');"
        "const pe=new PointerEvent('pointermove',{coalescedEvents:[p1,p2],predictedEvents:[p2]});"
        "const c1=pe.getCoalescedEvents(),c2=pe.getCoalescedEvents();"
        "assert(Array.isArray(c1)&&c1!==c2&&c1.length===2&&c1[0]===p1&&c1[1]===p2,'kept');"
        "c1.pop();assert(pe.getCoalescedEvents().length===2,'a fresh array each call');"
        "assert(pe.getPredictedEvents().length===1&&pe.getPredictedEvents()[0]===p2);"
        "assert(p1.getCoalescedEvents().length===0&&p1.getPredictedEvents().length===0,'untrusted: []');"
        "throws('TypeError',()=>new PointerEvent('x',{coalescedEvents:[{}]}));"
        "throws('TypeError',()=>new PointerEvent('x',{coalescedEvents:5}));"
        "throws('TypeError',()=>new PointerEvent('x',{coalescedEvents:null}));"
        "throws('TypeError',()=>new PointerEvent('x',{predictedEvents:[new MouseEvent('x')]}));"
        /* Each element converted as it is yielded: the first that is no
         * PointerEvent throws before the next is asked for. */
        "let asked=0;function* gen(){asked++;yield p1;asked++;yield {};asked++;yield p2}"
        "throws('TypeError',()=>new PointerEvent('x',{coalescedEvents:gen()}));assert(asked===2,'drained: '+asked);"
        /* The lists are defined, never [[Set]]: a page's setter on
         * Array.prototype sees none of them. */
        "let setter=0;Object.defineProperty(Array.prototype,'0',{set(v){setter++},configurable:true});"
        "const ps=new PointerEvent('x',{coalescedEvents:[p1]});"
        "assert(ps.getCoalescedEvents()[0]===p1&&ps.getCoalescedEvents().length===1&&setter===0,'defined: '+setter);"
        "delete Array.prototype[0];"
        "const m=Object.getOwnPropertyDescriptor(PointerEvent.prototype,'getCoalescedEvents');"
        "assert(typeof m.value==='function'&&m.value.length===0&&m.enumerable&&m.writable);"
        "throws('TypeError',()=>m.value.call(new MouseEvent('x')));"
        "assert(!('getCoalescedEvents' in new MouseEvent('x'))&&!('sourceCapabilities' in new Event('x')));",
        "caps: the interface, the member and the lists, constructed");
    /* A person's input (S1-S4, S8, S10, S11, S16, S18). The host sends no
     * wheel (S7). */
    dom_script(&f, POINTER_ASSERT CAPS_NAME
        "document.body.innerHTML='<div id=a></div><div id=b></div>';globalThis.heard=[];globalThis.objs=new Set();"
        "globalThis.moves=[];"
        "for(const t of ['pointerover','pointerenter','pointerdown','pointermove','pointerrawupdate','pointerup',"
        "'pointerout','pointerleave','gotpointercapture','lostpointercapture','mouseover','mouseenter','mousedown',"
        "'mousemove','mouseup','mouseout','mouseleave','click','auxclick','keydown','keyup'])"
        "document.addEventListener(t,e=>{heard.push(t+' '+cn(e));if(e.sourceCapabilities)objs.add(e.sourceCapabilities);"
        "if(t==='pointermove'||t==='pointerdown'||t==='pointerrawupdate')moves.push(e)},true);"
        "document.getElementById('a').onpointerdown=e=>{if(e.button===0)e.target.setPointerCapture(1)};",
        "caps: listeners");
    pointer_send(&f, "a", OS64_DOM_POINTER_MOVE, -1, 0);
    pointer_send(&f, "a", OS64_DOM_POINTER_DOWN, 0, 1);
    pointer_send(&f, "a", OS64_DOM_POINTER_UP, 0, 0);
    pointer_send(&f, "a", OS64_DOM_POINTER_DOWN, 1, 4);
    pointer_send(&f, "a", OS64_DOM_POINTER_UP, 1, 0);
    dom_script(&f, POINTER_ASSERT
        /* mouseenter and mouseleave are not among S1's captured types, so
         * they are not judged. */
        "const bad=heard.filter(s=>{const [t,c]=s.split(' ');if(t==='mouseenter'||t==='mouseleave')return false;"
        "return t.startsWith('pointer')||t.endsWith('capture')?c!=='null':c!=='idc'});"
        "assert(bad.length===0&&heard.includes('click idc')&&heard.includes('auxclick idc')&&"
        "heard.includes('mousemove idc')&&heard.includes('gotpointercapture null')&&"
        "heard.includes('lostpointercapture null'),'pointer family null, mouse family the object: '+heard.join());"
        "assert(objs.size===1&&[...objs][0].firesTouchEvents===false,'one object a window (S8)');"
        "assert(Object.getOwnPropertyNames([...objs][0]).length===0);heard=[];",
        "caps: the mouse family and its clicks carry the window's object, the pointer family null");
    dom_script(&f, POINTER_ASSERT
        "const rw=moves[0],mv=moves[1],dn=moves[2];"
        "assert(rw.type==='pointerrawupdate'&&mv.type==='pointermove'&&dn.type==='pointerdown',moves.map(e=>e.type).join());"
        "const r1=rw.getCoalescedEvents();assert(r1.length===1&&r1[0]!==rw&&r1[0].type==='pointerrawupdate'&&"
        "r1[0].isTrusted&&r1[0].target===rw.target,'a raw update coalesces to one copy of itself (S10)');"
        "const l1=mv.getCoalescedEvents(),l2=mv.getCoalescedEvents();"
        "assert(l1.length===1&&l1!==l2&&l1[0]===l2[0],'one copy, the same each call (S10, S18)');"
        "const c=l1[0];assert(c!==mv&&c instanceof PointerEvent&&c.type==='pointermove'&&c.isTrusted);"
        "assert(!c.bubbles&&!c.cancelable&&!c.composed,'flags false');"
        "assert(c.target===mv.target&&c.currentTarget===null&&c.eventPhase===0&&c.timeStamp===mv.timeStamp);"
        "assert(c.clientX===mv.clientX&&c.clientY===mv.clientY&&c.screenX===mv.screenX&&c.pageX===mv.pageX);"
        "assert(c.buttons===mv.buttons&&c.button===mv.button&&c.pointerId===mv.pointerId&&"
        "c.pointerType===mv.pointerType&&c.isPrimary===mv.isPrimary&&c.pressure===mv.pressure);"
        "assert(c.view===window&&c.relatedTarget===null&&c.detail===0&&c.sourceCapabilities===null);"
        "assert(c.getCoalescedEvents().length===0&&c.getPredictedEvents().length===0);"
        "assert(mv.getPredictedEvents().length===0,'predicted [] (S12)');"
        "assert(dn.getCoalescedEvents().length===0,'a press: [] (S11)');",
        "caps: a person's move coalesces to one copy of itself");
    os64_dom_event_t keyed = {.type = "click", .bubbles = true, .cancelable = true, .kind = OS64_DOM_EVENT_POINTER,
                              .positionless = true, .button = 0, .pointer_id = -1, .pointer_type = ""};
    os64_dom_event_t key = {.type = "keydown", .bubbles = true, .cancelable = true, .kind = OS64_DOM_EVENT_KEY,
                            .key = "Enter", .key_code = 13};
    os64_dom_event_t key_up = key;
    key_up.type = "keyup";
    bool prevented = false;
    os64_js_outcome_t out;
    check(os64_dom_dispatch(f.binding, native_id(f.document->document, "b"), &key, &prevented, &out) == OS64_JS_OK &&
          os64_dom_dispatch(f.binding, native_id(f.document->document, "b"), &key_up, &prevented, &out) == OS64_JS_OK &&
          os64_dom_dispatch(f.binding, native_id(f.document->document, "b"), &keyed, &prevented, &out) == OS64_JS_OK,
          "caps: a key, its release and its click dispatched");
    dom_script(&f, POINTER_ASSERT
        "assert(heard.join()==='keydown idc,keyup idc,click null',"
        "'a key and its release carry the object, its click null (S4, S16): '+heard);"
        "heard=[];document.getElementById('b').click();assert(heard.join()==='click null','click(): '+heard);",
        "caps: a key and its release carry the object; a key's click and click() carry null");
    fixture_free(&f);

    /* A move into a shadow tree, row by row as Chrome 159 answers (kit
     * frames-f3/click c3_r1.html's capture, an open tree; a closed one is
     * retargeted the same): one sample per target the event is asked
     * under, each keeping its target. The sample kept at the document's
     * capture names the host throughout, inside the tree and after the
     * dispatch; inside, the call answers another sample, naming the inner
     * node; outside again, the first. */
    for (int closed = 0; closed < 2; closed++) {
        os64_dom_options_t options = os64_dom_default_options();
        options.shadow_trees = true;
        DomFixture s = fixture_new(&options);
        if (!fixture_ready(&s)) return;
        char setup[2048];
        snprintf(setup, sizeof(setup), POINTER_ASSERT
            "document.body.innerHTML='<div id=h></div>';const h=document.getElementById('h');"
            "const r=h.attachShadow({mode:'%s'});r.innerHTML='<div id=in></div>';const inner=r.firstChild;"
            "globalThis.rows=[];globalThis.kept=null;globalThis.ev=null;globalThis.innerSample=null;"
            "const n=t=>t===null?'null':t===h?'host':t===inner?'inner':t===document?'doc':'other';"
            "const k=e=>n(kept.target)+' '+n(kept.currentTarget)+' '+kept.eventPhase;"
            "document.addEventListener('pointermove',e=>{ev=e;kept=e.getCoalescedEvents()[0];"
            "rows.push('doc capture: event '+n(e.target)+', kept '+k(e))},true);"
            "h.addEventListener('pointermove',e=>rows.push('host capture: event '+n(e.target)+' '+e.eventPhase+"
            "', kept '+k(e)+', again kept '+(e.getCoalescedEvents()[0]===kept)),true);"
            "inner.addEventListener('pointermove',e=>{rows.push('inner before: event '+n(e.target)+', kept '+k(e));"
            "const a=e.getCoalescedEvents()[0],b=e.getCoalescedEvents()[0];innerSample=a;"
            "rows.push('inner asking: again kept '+(a===kept)+', it '+n(a.target)+' '+n(a.currentTarget)+' '+"
            "a.eventPhase+', twice the same '+(a===b)+', kept '+k(e))});"
            "h.addEventListener('pointermove',e=>rows.push('host bubble: again kept '+(e.getCoalescedEvents()[0]===kept)+"
            "', kept '+k(e)));"
            "document.addEventListener('pointermove',e=>rows.push('doc bubble: event '+n(e.target)+', kept '+k(e)));"
            "globalThis.after=()=>'after: event '+n(ev.target)+' '+ev.eventPhase+', kept '+k(ev)+', again kept '+"
            "(ev.getCoalescedEvents()[0]===kept)+', inner sample '+n(innerSample.target);",
            closed ? "closed" : "open");
        dom_script(&s, setup, "caps: a shadow tree's listeners");
        os64_html_node_t *host = native_id(s.document->document, "h");
        os64_dom_pointer_sample_t sample = {.action = OS64_DOM_POINTER_MOVE,
            .hit = host != NULL && host->shadow_root != NULL ? native_id(host->shadow_root->first_child, "in") : NULL,
            .event = {.page_coordinates = true, .button = -1}};
        check(sample.hit != NULL, "caps: the shadow tree's inner node");
        check(sample.hit != NULL && os64_dom_pointer_dispatch(s.binding, &sample, NULL, NULL, NULL, &out) == OS64_JS_OK,
              "caps: a move inside a shadow tree");
        dom_script(&s, POINTER_ASSERT
            "rows.push(after());const want=['doc capture: event host, kept host null 0',"
            "'host capture: event host 2, kept host null 0, again kept true',"
            "'inner before: event inner, kept host null 0',"
            "'inner asking: again kept false, it inner null 0, twice the same true, kept host null 0',"
            "'host bubble: again kept true, kept host null 0',"
            "'doc bubble: event host, kept host null 0',"
            "'after: event host 0, kept host null 0, again kept true, inner sample inner'];"
            "for(let i=0;i<want.length;i++)assert(rows[i]===want[i],'row '+i+': '+rows[i]);"
            "assert(rows.length===want.length,rows.join(' | '));",
            closed ? "caps: a closed shadow tree's samples, one per target, each keeping its target"
                   : "caps: an open shadow tree's samples, one per target, each keeping its target (c3_r1)");
        fixture_free(&s);
    }
}
/* Item 8's names in a secure context and an insecure one, one row a name
 * (kit frames-f3/click c3_r1.html's capture, Chrome 159 on https and on
 * plain http): getCoalescedEvents is [SecureContext], the rest are not, and
 * the init dictionaries' members are read on both. */
static void pointer_caps_secure_cases(void)
{
    static const struct { const char *name, *expression, *secure, *insecure; } kNames[] = {
        {"PointerEvent.prototype.getCoalescedEvents", "'getCoalescedEvents' in PointerEvent.prototype", "true", "false"},
        {"PointerEvent.prototype.getPredictedEvents", "'getPredictedEvents' in PointerEvent.prototype", "true", "true"},
        {"InputDeviceCapabilities", "typeof InputDeviceCapabilities", "function", "function"},
        {"InputDeviceCapabilities.prototype.firesTouchEvents", "'firesTouchEvents' in InputDeviceCapabilities.prototype",
         "true", "true"},
        {"UIEvent.prototype.sourceCapabilities", "'sourceCapabilities' in UIEvent.prototype", "true", "true"},
        {"PointerEventInit's coalescedEvents and predictedEvents",
         "(()=>{const s=[];new PointerEvent('x',Object.defineProperties({},{coalescedEvents:{get(){s.push('co')}},"
         "predictedEvents:{get(){s.push('pr')}}}));return s.join()})()", "co,pr", "co,pr"},
        {"UIEventInit's sourceCapabilities",
         "(()=>{let s='';new UIEvent('x',{get sourceCapabilities(){s='read'}});return s})()", "read", "read"},
        {"InputDeviceCapabilitiesInit's firesTouchEvents",
         "(()=>{let s='';new InputDeviceCapabilities({get firesTouchEvents(){s='read'}});return s})()", "read", "read"},
        {"getPredictedEvents on a PointerEvent made with predictedEvents [a]",
         "String(new PointerEvent('x',{predictedEvents:[new PointerEvent('y')]}).getPredictedEvents().length)", "1",
         "1"},
    };
    for (int insecure = 0; insecure < 2; insecure++) {
        os64_dom_options_t options = os64_dom_default_options();
        if (insecure) options.url = "http://example.test/pointer";
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) return;
        dom_script(&f, POINTER_ASSERT, "caps secure: setup");
        for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); i++) {
            char script[1024], label[256];
            const char *want = insecure ? kNames[i].insecure : kNames[i].secure;
            snprintf(script, sizeof(script),
                     "{const got=String(%s);assert(got==='%s',\"%s: \"+got)}", kNames[i].expression, want,
                     kNames[i].name);
            snprintf(label, sizeof(label), "caps %s: %s is %s", insecure ? "insecure" : "secure", kNames[i].name, want);
            dom_script(&f, script, label);
        }
        fixture_free(&f);
    }
}
#undef CAPS_NAME
static void dom_pointer_cases(void)
{
    pointer_capture_callbacks();
    pointer_cancel_clock();
    pointer_coalesce_clock();
    pointer_click2_cases();
    pointer_caps_cases();
    pointer_caps_secure_cases();
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, POINTER_ASSERT
        "var pe=new PointerEvent('x',{clientX:1.25,buttons:1,pointerId:7,pointerType:'pen',pressure:0.5});"
        "assert(pe instanceof PointerEvent&&pe instanceof MouseEvent&&pe instanceof UIEvent&&pe instanceof Event);"
        "assert(Object.getPrototypeOf(PointerEvent)===MouseEvent);"
        "assert(pe.clientX===1.25&&pe.pointerId===7&&pe.pointerType==='pen'&&pe.pressure===0.5);"
        "assert(pe.width===1&&pe.height===1&&!pe.isPrimary&&pe.tiltX===0&&pe.twist===0);"
        "document.body.innerHTML='<div id=outer><div id=a></div><div id=b></div></div>';"
        "globalThis.a=document.getElementById('a');globalThis.b=document.getElementById('b');"
        "globalThis.log=[];globalThis.pressures=[];"
        "for(let n of ['pointerdown','pointermove','pointerup','pointercancel','gotpointercapture','lostpointercapture',"
        "'mousedown','mousemove','mouseup','click','auxclick'])document.addEventListener(n,e=>{"
        "log.push(n+':'+(e.target.id||'doc'));"
        "if(['pointerdown','pointermove','pointerup','pointercancel'].includes(n))pressures.push(n+':'+e.pressure);"
        "if(n==='pointerdown')assert(e.clientX===10/3&&e.pageX===16.5)});"
        "var bad=false;try{a.setPointerCapture(1)}catch(e){bad=e.name==='NotFoundError'}assert(bad);"
        "a.onpointerdown=e=>{a.setPointerCapture(e.pointerId);assert(a.hasPointerCapture(1));e.preventDefault()};",
        "pointer: constructors and capture setup");
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    pointer_send(&f,"b",OS64_DOM_POINTER_MOVE,-1,1);
    pointer_send(&f,"b",OS64_DOM_POINTER_UP,0,0);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerdown:a,gotpointercapture:a,pointermove:a,pointerup:a,lostpointercapture:a,click:a',log.join());"
        "assert(pressures.join()==='pointerdown:0.5,pointermove:0.5,pointerup:0',pressures.join());"
        "assert(!a.hasPointerCapture(1));log=[];a.onpointerdown=null;",
        "pointer: capture, suppression and captured click ordering");
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    pointer_send(&f,"b",OS64_DOM_POINTER_UP,0,0);
    dom_script(&f, POINTER_ASSERT
        "assert(log.join()==='pointerdown:a,mousedown:a,pointerup:b,mouseup:b,click:outer',log.join());"
        "log=[];pressures=[];a.onpointerdown=e=>a.setPointerCapture(e.pointerId);",
        "pointer: uncaptured common-ancestor activation");
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    pointer_send(&f,"b",OS64_DOM_POINTER_MOVE,-1,1);
    os64_dom_pointer_cancel(f.binding);
    pointer_send(&f,"b",OS64_DOM_POINTER_MOVE,-1,1);
    pointer_send(&f,"b",OS64_DOM_POINTER_UP,0,0);
    dom_script(&f, POINTER_ASSERT
        "assert(log.includes('pointercancel:a')&&log.includes('lostpointercapture:a'));"
        "assert(pressures.join()==='pointerdown:0.5,pointermove:0.5,pointercancel:0.5',pressures.join());"
        "assert(!log.some(x=>x.startsWith('click:')||x.startsWith('pointerup:')),log.join());"
        "log=[];a.onpointerdown=null;",
        "pointer: loss cancels and consumes the physical tail");
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,1,5);
    pointer_send(&f,"a",OS64_DOM_POINTER_UP,1,1);
    pointer_send(&f,"a",OS64_DOM_POINTER_UP,0,0);
    dom_script(&f, POINTER_ASSERT
        "assert(log.filter(x=>x==='pointerdown:a').length===1&&log.filter(x=>x==='pointerup:a').length===1,log.join());"
        "assert(log.includes('auxclick:a')&&log.includes('click:a'),log.join());",
        "pointer: chord transitions keep one pointer stream");
    dom_script(&f, POINTER_ASSERT
        "log=[];a.onpointerdown=e=>a.setPointerCapture(1);"
        "a.onpointermove=e=>{assert(e instanceof PointerEvent&&e.pointerType==='mouse'&&e.isPrimary);"
        "assert(e.pressure===0.5);b.setPointerCapture(1)};",
        "pointer: transfer setup");
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    pointer_send(&f,"a",OS64_DOM_POINTER_MOVE,-1,1);
    pointer_send(&f,"a",OS64_DOM_POINTER_MOVE,-1,1);
    dom_script(&f, POINTER_ASSERT
        "assert(log.filter(x=>x.indexOf('pointer')>=0).slice(-3).join()==='lostpointercapture:a,gotpointercapture:b,pointermove:b');"
        "document.addEventListener('lostpointercapture',e=>{if(e.target===document)log.push('fallback')});a.onpointermove=null;b.remove();",
        "pointer: capture transfer and removal");
    pointer_send(&f,"a",OS64_DOM_POINTER_MOVE,-1,1);
    pointer_send(&f,"a",OS64_DOM_POINTER_UP,0,0);
    dom_script(&f, POINTER_ASSERT
        "assert(log.includes('fallback'));a.onpointerdown=null;a.onpointermove=null;log=[];"
        "a.setPointerCapture(1);assert(!a.hasPointerCapture(1));"
        "var bad=false;try{b.setPointerCapture(1)}catch(e){bad=e.name==='InvalidStateError'}assert(bad);"
        "a.dispatchEvent(new PointerEvent('pointerdown',{pointerId:9,buttons:1}));"
        "bad=false;try{a.setPointerCapture(9)}catch(e){bad=e.name==='NotFoundError'}assert(bad);"
        "log=[];a.onpointerdown=e=>a.setPointerCapture(1);",
        "pointer: detached/hover errors and synthetic input isolation");
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    for (int n=0;n<32;n++) pointer_send(&f,"outer",OS64_DOM_POINTER_MOVE,-1,1);
    pointer_send(&f,"outer",OS64_DOM_POINTER_UP,0,0);
    dom_script(&f, POINTER_ASSERT
        "assert(log.filter(x=>x==='pointermove:a').length===32);"
        "assert(log.filter(x=>x==='click:a').length===1);"
        "let p=new PointerEvent('x',{tiltY:45});assert(p.azimuthAngle===Math.PI/2&&p.altitudeAngle===Math.PI/4);"
        "p=new PointerEvent('x',{altitudeAngle:Math.PI/4});assert(p.tiltX===45&&p.tiltY===0);"
        "p=new PointerEvent('x',{tiltX:45,azimuthAngle:1});assert(p.altitudeAngle===Math.PI/2&&p.azimuthAngle===1);"
        "p=new PointerEvent('x',{twist:-1});assert(p.twist===-1);",
        "pointer: complete drag batch and orientation dictionaries");
    fixture_free(&f);
    f=fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, POINTER_ASSERT
        "document.body.innerHTML='';var moves=0,ups=0,cancels=0,enters=0;"
        "for(let id of ['a','b']){let parent=document.body;for(let n=0;n<20;n++){"
        "let child=document.createElement('div');parent.appendChild(child);parent=child}parent.id=id}"
        "document.onpointermove=()=>moves++;document.onpointerup=()=>ups++;"
        "document.onpointercancel=()=>cancels++;"
        "document.addEventListener('pointerenter',()=>enters++,true);",
        "pointer: deep boundary batch setup");
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    for (int n=0;n<32;n++) pointer_send(&f,n%2?"a":"b",OS64_DOM_POINTER_MOVE,-1,1);
    pointer_send(&f,"a",OS64_DOM_POINTER_UP,0,0);
    dom_script(&f, POINTER_ASSERT
        "assert(moves===32&&ups===1&&cancels===0&&enters>600,[moves,ups,cancels,enters].join());",
        "pointer: deep boundary expansion cannot overflow a full native batch");
    fixture_free(&f);
    /* Chrome 159's button and which (kit frames-f3/click DESIGN_STATE.md
     * § C1.D and CLICK2_STATE.md §§ B3 to B5, from the c1 and c2
     * captures): which is the event's button plus one, MouseEvent's button
     * never below 0, mousemove's button the held one or none, a boundary
     * event a move made none in the pointer family and the held one in the
     * mouse family, one a press or a release made that sample's button,
     * pointermove's the one its sample changed. The held set, buttons, is
     * the sample's on every event of both twins. */
    f=fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, POINTER_ASSERT
        "document.body.innerHTML='<div id=a></div><div id=b></div>';globalThis.rows=[];"
        "for(let n of ['pointerover','mouseover','pointermove','mousemove','pointerdown','mousedown',"
        "'gotpointercapture','pointerup','mouseup','click'])"
        "document.addEventListener(n,e=>rows.push(n+' '+e.button+' '+e.which+' '+e.buttons));"
        "assert(new MouseEvent('mouseover').which===1&&new PointerEvent('pointermove').which===1,"
        "'a constructed event\\'s which is its button plus one');"
        "var po=new PointerEvent('pointerover',{button:-1});assert(po.button===-1&&po.which===0,'button -1: which 0');",
        "pointer: button and which setup");
    pointer_send(&f,"a",OS64_DOM_POINTER_MOVE,-1,0);
    dom_script(&f, POINTER_ASSERT
        "assert(rows.join()==='pointerover -1 0 0,mouseover 0 0 0,pointermove -1 0 0,mousemove 0 0 0',"
        "'no button held: '+rows.join());rows=[];document.getElementById('a').onpointerdown="
        "e=>e.target.setPointerCapture(e.pointerId);",
        "pointer: no button held");
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    pointer_send(&f,"b",OS64_DOM_POINTER_MOVE,-1,1);
    pointer_send(&f,"b",OS64_DOM_POINTER_UP,0,0);
    /* The over at b comes after the capture's release, made by the release:
     * the release's button in both families (CLICK2_STATE.md § B5). */
    dom_script(&f, POINTER_ASSERT
        "assert(rows.join()==='pointerdown 0 1 1,mousedown 0 1 1,gotpointercapture -1 0 1,pointermove -1 0 1,"
        "mousemove 0 1 1,pointerup 0 1 0,mouseup 0 1 0,click 0 1 0,pointerover 0 1 0,mouseover 0 1 0',"
        "'left held, captured, then over b after the release: '+rows.join());rows=[];"
        "document.getElementById('a').onpointerdown=e=>e.target.setPointerCapture(e.pointerId);",
        "pointer: left held");
    /* A capture taken at a press and given at the release that follows it
     * with no move between: gotpointercapture still reports none, not the
     * release's button. */
    pointer_send(&f,"a",OS64_DOM_POINTER_DOWN,0,1);
    pointer_send(&f,"a",OS64_DOM_POINTER_UP,0,0);
    dom_script(&f, POINTER_ASSERT
        "var got=rows.filter(r=>r.startsWith('gotpointercapture'));"
        "assert(got.join()==='gotpointercapture -1 0 0','gotpointercapture at the release: '+rows.join());rows=[];"
        "document.getElementById('a').onpointerdown=null;",
        "pointer: gotpointercapture at a release reports none");
    pointer_send(&f,"b",OS64_DOM_POINTER_MOVE,-1,0);
    dom_script(&f, POINTER_ASSERT "rows=[];", "pointer: back over b");
    /* A move with the secondary held makes the boundary events with none in
     * the pointer family and the held one in the mouse family (B3). */
    pointer_send(&f,"b",OS64_DOM_POINTER_DOWN,2,2);
    pointer_send(&f,"a",OS64_DOM_POINTER_MOVE,-1,2);
    dom_script(&f, POINTER_ASSERT
        "var over=rows.filter(r=>r.startsWith('pointerover')||r.startsWith('mouseover')||r.indexOf('move')>=0);"
        "assert(over.join()==='pointerover -1 0 2,mouseover 2 3 2,pointermove -1 0 2,mousemove 2 3 2',"
        "'right held: '+over.join());",
        "pointer: right held");
    pointer_send(&f,"a",OS64_DOM_POINTER_UP,2,0);
    /* A cancel owed when a release arrives makes its boundary events as a
     * cancel, not as that release or the press before it: no button (-1
     * in the pointer family, 0 in the mouse family), the held set emptied. */
    dom_script(&f, POINTER_ASSERT
        "rows=[];for(let n of ['pointerout','mouseout'])document.addEventListener(n,e=>rows.push(n+' '+e.button+' '+e.buttons));",
        "pointer: a cancel's boundary setup");
    pointer_send(&f,"b",OS64_DOM_POINTER_DOWN,2,2);
    dom_script(&f, POINTER_ASSERT "rows=[];", "pointer: the press's own rows let go");
    os64_dom_pointer_cancel(f.binding);
    pointer_send(&f,"b",OS64_DOM_POINTER_UP,2,0);
    dom_script(&f, POINTER_ASSERT
        "var out=rows.filter(r=>r.indexOf('out ')>=0);"
        "assert(out.join()==='pointerout -1 0,mouseout 0 0','a cancel\\'s out events: '+rows.join());",
        "pointer: a cancel's boundary events report no button");
    fixture_free(&f);
    // Refuse early down and capture-transition allocations. Teardown must
    // release persistent capture, transition snapshots and ancestor paths.
    // Each allocation in turn, to the first cut the dispatch never reaches.
    for (int transition=0;transition<2;transition++) for (size_t cut=1;;cut++) {
        DomFixture failure=fixture_new(NULL);
        if (!fixture_ready(&failure)) { fixture_free(&failure); break; }
        dom_script(&failure,"document.body.innerHTML='<div id=a></div>';"
            "document.onpointerdown=e=>e.target.setPointerCapture(e.pointerId)","pointer: refusal setup");
        os64_dom_pointer_sample_t sample={.action=OS64_DOM_POINTER_DOWN,
            .hit=native_id(failure.document->document,"a"),.event={.button=0,.buttons=1}};
        os64_js_outcome_t out;
        if (transition) {
            pointer_send(&failure,"a",OS64_DOM_POINTER_DOWN,0,1);
            sample.action=OS64_DOM_POINTER_MOVE;sample.event.button=-1;
        }
        cut_arm(&binding_cut, dom_attempts+cut);
        (void)os64_dom_pointer_dispatch(failure.binding,&sample,NULL,NULL,NULL,&out);
        bool reached=cut_end(&binding_cut);
        fixture_free(&failure);
        if (!reached) break;
    }

}

#undef POINTER_ASSERT
