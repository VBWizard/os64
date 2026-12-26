/* THE FOCUS (libdom/focus.c; docs/design/pending/FOCUS.md): a case per row
 * of FOCUS.md § 1 that F1 covers, each named by the Chrome capture it
 * matches (c01 to c13, c16, c17, c21, d01 to d06, d10, b01 to b03, and a
 * person's presses p04, p08, p09 and p10, the f5 and f7 to f14 pages); § 2's test of what is
 * focusable, the style asked last and primed once a call; the person's
 * door (os64_dom_focus_at) with the host's `commit`, and the window's focus
 * adopted (os64_dom_focus_adopt); the asks the host follows; and F2's state
 * bits, the window's word on the focus, the removal fixup and the focus
 * step (dom_focus_state_cases). */
#include <dom/pointer.h>

/* The host's side, faked: the asks it was given, the style's answers (an
 * element with a data-hidden attribute is not rendered, nor is an area or
 * what is inside a canvas with data-replaced, one with data-invisible is
 * not visible, one with data-contents is display: contents) with a count
 * of priming calls, and the
 * `commit` hook, which owes `change` for the element named by
 * focus_edited when it is left. */
static unsigned focus_asks_focus, focus_asks_blur;
static const os64_html_node_t *focus_asked;
static unsigned focus_primes, focus_lookups;
static unsigned focus_commits_taking, focus_commits_leaving;
static const char *focus_edited;
/* The style the fake answers from beyond the document: the id it hides as
 * a media query would (focus_style_hides), and the generation it says
 * (focus_style_generation_now), which a case moves by hand or leaves
 * still. */
static const char *focus_style_hides;
static uint64_t focus_style_generation_now;

static uint64_t focus_style_generation(void *opaque)
{
    (void)opaque;
    return focus_style_generation_now;
}

static void focus_activate(void *opaque, const os64_html_node_t *node, os64_dom_activation_t what)
{
    (void)opaque;
    if (what == OS64_DOM_ACTIVATE_FOCUS) focus_asks_focus++;
    if (what == OS64_DOM_ACTIVATE_BLUR) focus_asks_blur++;
    focus_asked = node;
}

static bool focus_text_style(void *opaque, const os64_html_node_t *element, os64_dom_text_style_t *out)
{
    (void)opaque;
    if (element == NULL) {
        focus_primes++;
        return true;
    }
    focus_lookups++;
    out->rendered = true;
    out->visible = true;
    for (const os64_html_node_t *at = element; at != NULL; at = at->parent) {
        if (at->kind != OS64_HTML_ELEMENT) continue;
        if (os64_html_attr(at, "data-hidden") != NULL) out->rendered = false;
        /* A canvas the page draws lays out none of its fallback. */
        if (at != element && at->tag == OS64_HTML_TAG_CANVAS && os64_html_attr(at, "data-replaced") != NULL)
            out->rendered = false;
    }
    /* libflow's UA sheet: an area is display: none. */
    if (element->tag == OS64_HTML_TAG_AREA) out->rendered = false;
    if (os64_html_attr(element, "data-invisible") != NULL) out->visible = false;
    const os64_html_attr_t *id = os64_html_attr(element, "id");
    if (focus_style_hides != NULL && id != NULL && strcmp(id->value, focus_style_hides) == 0) out->rendered = false;
    if (os64_html_attr(element, "data-contents") != NULL) out->display = OS64_DOM_TEXT_CONTENTS;
    return true;
}

static bool focus_commit(void *opaque, const os64_html_node_t *node, bool leaving)
{
    (void)opaque;
    if (!leaving) {
        focus_commits_taking++;
        return false;
    }
    focus_commits_leaving++;
    const os64_html_attr_t *id = os64_html_attr(node, "id");
    return focus_edited != NULL && id != NULL && strcmp(id->value, focus_edited) == 0;
}

static const char focus_html[] =
    "<!doctype html><html><body>"
    "<input id=a><input id=b><input id=c>"
    "<div id=d tabindex=0>d<span id=ds>s</span></div><div id=neg tabindex=-1>n</div><div id=plain>p</div>"
    "<a id=link href=#x>l</a><a id=nolink>n</a><button id=btn>b</button>"
    "<input id=hid type=hidden><input id=dis disabled><input id=ro readonly><input id=radio type=radio>"
    "<fieldset disabled><legend><input id=leg></legend><input id=fs></fieldset>"
    "<div inert><input id=inert></div>"
    "<details><summary id=sum>s</summary><summary id=sum2>t</summary><input id=closed></details>"
    "<details open><input id=open></details>"
    "<div id=ce contenteditable>e</div><label id=lab for=a>L</label><select id=sel></select><textarea id=ta></textarea>"
    "<audio id=au controls></audio><video id=vi></video>"
    "<input id=gone data-hidden><input id=ghost data-invisible><div data-hidden><input id=under></div>"
    "<div id=host></div><div id=host2></div><p id=out></p>"
    "</body></html>";

/* The log the cases read: each focus event at the document's capture, as
 * "type target rel related act active", ids or tag names. */
#define FOCUS_LOG \
    "globalThis.log=[];const name=n=>n?(n.id||n.nodeName.toLowerCase()):'-';" \
    "for(const t of ['focus','blur','focusin','focusout','change'])" \
    "document.addEventListener(t,e=>log.push(t+' '+name(e.target)+' rel '+name(e.relatedTarget)+' act '+name(document.activeElement)),true);" \
    "globalThis.take=()=>{const s=log.join('|');log.length=0;return s};" \
    "globalThis.$=id=>document.getElementById(id);" \
    "globalThis.is=(got,want,m)=>assert(got===want,(m||'')+': got '+got+', wanted '+want);"

static DomFixture focus_fixture(bool modern)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = DOCUMENT_URL;
    options.modern = modern;
    options.shadow_trees = modern;
    options.activate = focus_activate;
    options.commit = focus_commit;
    DomFixture f = document_fixture(focus_html, "utf-8", &options);
    if (f.binding != NULL) os64_dom_set_text_style(f.binding, focus_text_style, NULL);
    if (f.binding != NULL) os64_dom_set_style_generation(f.binding, focus_style_generation, NULL);
    focus_style_hides = NULL;
    focus_style_generation_now = 1;
    focus_asks_focus = focus_asks_blur = 0;
    focus_asked = NULL;
    focus_primes = focus_lookups = focus_commits_taking = focus_commits_leaving = 0;
    focus_edited = NULL;
    return f;
}

static void dom_focus_step_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG
        /* c01: nothing focused. d10: focus() answers undefined. */
        "is(document.activeElement,document.body,'c01 before');"
        "is($('a').focus(),undefined,'d10');"
        "is(take(),'focus a rel - act a|focusin a rel - act a','c01');is(document.activeElement,$('a'),'c01 after');"
        /* c02: from a to b, activeElement the body while a's two run. */
        "$('b').focus();"
        "is(take(),'blur a rel b act body|focusout a rel b act body|focus b rel a act b|focusin b rel a act b','c02');"
        /* c03: blur. */
        "is($('b').blur(),undefined,'d10 blur');"
        "is(take(),'blur b rel - act body|focusout b rel - act body','c03');is(document.activeElement,document.body,'c03 after');"
        /* c04 to c08, d01: nothing. */
        "$('a').focus();take();$('c').blur();$('a').focus();document.body.blur();"
        "document.body.focus();document.documentElement.focus();"
        "is(take(),'','c04 c05 c08 d01');is(document.activeElement,$('a'),'c04 c05 unchanged');",
        "focus: c01 to c05, c08, d01, d10");
    check(focus_asks_focus == 3 && focus_asks_blur == 1 && focus_asked == native_id(f.document->document, "a"),
          "focus: each move asks the host once, the last ask for a");
    dom_script(&f, STORAGE_ASSERT
        /* c06, c07: what is focusable, and what is not. */
        "for(const id of ['plain','nolink','hid','dis','fs','inert','closed','sum2','lab','vi','gone','ghost','under']){"
        "$('c').focus();take();$(id).focus();is(document.activeElement,$('c'),'c07 not '+id);is(take(),'','c07 quiet '+id)}"
        "for(const id of ['a','d','neg','link','btn','ro','radio','leg','sum','open','ce','sel','ta','au']){"
        "$('c').focus();$(id).focus();is(document.activeElement,$(id),'c07 '+id)}"
        /* c09: shown earlier in the same task, the style read fresh. */
        "$('c').focus();$('gone').removeAttribute('data-hidden');$('gone').focus();is(document.activeElement,$('gone'),'c09');"
        "$('gone').setAttribute('data-hidden','');$('a').focus();",
        "focus: c06, c07, c09");
    /* The style is asked last, once a call, primed first: a div with no
     * tabindex asks nothing at all. */
    unsigned primes = focus_primes, lookups = focus_lookups;
    dom_script(&f, "document.getElementById('plain').focus();document.getElementById('dis').focus()",
               "focus: no style for what fails earlier");
    check(focus_primes == primes && focus_lookups == lookups, "focus: § 2's cheaper tests ask no style");
    dom_script(&f, "for(let i=0;i<100;i++)document.getElementById(i%2?'a':'b').focus()", "focus: a hundred moves");
    check(focus_primes == primes + 100 && focus_lookups == lookups + 100,
          "focus: a hundred focus() calls prime the style once each and look once each");
    dom_script(&f, STORAGE_ASSERT
        /* f7 (Chrome 159): a summary is focusable when it is its details'
         * first summary, and not otherwise, the details open; so are a
         * plaintext-only editing host and an SVG link with either href.
         * f11: a contenteditable element inside an editable one is no
         * editing host and is not focusable; one whose parent says
         * contenteditable=false is. */
        "{const box=document.createElement('div');document.body.append(box);"
        "box.innerHTML='<details open><summary id=os1>s</summary><summary id=os2>t</summary></details><summary id=lone>l</summary>"
        "<div id=pt contenteditable=plaintext-only>p</div>"
        "<div id=pe contenteditable><span id=ch contenteditable>c</span></div>"
        "<div contenteditable=false><span id=eh contenteditable>e</span></div>"
        "<svg><a id=sa href=#x><text>a</text></a><a id=sx xlink:href=#x><text>x</text></a><a id=sn><text>n</text></a></svg>';"
        "for(const [id,yes] of [['os1',1],['os2',0],['lone',0],['pt',1],['pe',1],['ch',0],['eh',1],['sa',1],['sx',1],['sn',0]]){$('c').focus();$(id).focus();"
        "is(document.activeElement,yes?$(id):$('c'),'f7 '+id)}box.remove()}"
        /* f8 (Chrome 159): an element outside the window's tree, detached
         * or in a template's contents, is not focusable. */
        "{const x=document.createElement('input'),t=document.createElement('template');t.innerHTML='<input>';"
        "for(const n of [x,t.content.firstChild]){$('c').focus();n.focus();is(document.activeElement,$('c'),'f8 outside')}}",
        "focus: f7, what is focusable beyond c07");
    fixture_free(&f);
}

static void dom_focus_reentry_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG
        /* c10: b's focus listener moves the focus to c: b's focusin is skipped. */
        "$('a').focus();take();"
        "{const l=()=>$('c').focus();$('b').addEventListener('focus',l);$('b').focus();$('b').removeEventListener('focus',l)}"
        "is(take(),'blur a rel b act body|focusout a rel b act body|focus b rel a act b|"
        "blur b rel c act body|focusout b rel c act body|focus c rel b act c|focusin c rel b act c','c10');"
        "is(document.activeElement,$('c'),'c10 after');"
        /* c11: a's blur listener moves the focus to b: c's move is abandoned,
         * and a's focusout names nobody. */
        "$('a').focus();take();"
        "{const l=()=>$('b').focus();$('a').addEventListener('blur',l);$('c').focus();$('a').removeEventListener('blur',l)}"
        "is(take(),'blur a rel c act body|focus b rel - act b|focusin b rel - act b|focusout a rel - act b','c11');"
        "is(document.activeElement,$('b'),'c11 after');"
        /* c12: the same from a's focusout. */
        "$('a').focus();take();"
        "{const l=()=>$('b').focus();$('a').addEventListener('focusout',l);$('c').focus();$('a').removeEventListener('focusout',l)}"
        "is(take(),'blur a rel c act body|focusout a rel c act body|focus b rel - act b|focusin b rel - act b','c12');"
        "is(document.activeElement,$('b'),'c12 after');"
        /* c13: b blurs itself in its own focus listener. */
        "$('a').focus();take();"
        "{const l=()=>$('b').blur();$('b').addEventListener('focus',l);$('b').focus();$('b').removeEventListener('focus',l)}"
        "is(take(),'blur a rel b act body|focusout a rel b act body|focus b rel a act b|blur b rel - act body|focusout b rel - act body','c13');"
        "is(document.activeElement,document.body,'c13 after');"
        /* c17: preventDefault in focus and focusin changes nothing. */
        "{const p=e=>e.preventDefault();$('a').addEventListener('focus',p);$('a').addEventListener('focusin',p);"
        "$('a').focus();is(document.activeElement,$('a'),'c17');$('a').removeEventListener('focus',p);$('a').removeEventListener('focusin',p)}"
        /* c21: an untrusted FocusEvent is an event, not a move. */
        "take();$('b').dispatchEvent(new FocusEvent('focus'));is(document.activeElement,$('a'),'c21');"
        /* d06: a button's click is nothing for the focus. */
        "$('btn').click();is(document.activeElement,$('a'),'d06');"
        /* A focused element taken out of the tree reads as none (its
         * events are F2's, at the verb). */
        "take();$('a').remove();is(document.activeElement,document.body,'removed');document.body.prepend($('a'));"
        "is(document.activeElement,document.body,'put back, not refocused');",
        "focus: c10 to c13, c17, c21, d06");
    fixture_free(&f);
}

static void dom_focus_shape_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG
        /* c16, d02: the four are trusted, composed FocusEvents that cannot be
         * cancelled; focus and blur do not bubble, focusin and focusout do. */
        "globalThis.seen=[];for(const t of ['focus','blur','focusin','focusout'])"
        "$('a').addEventListener(t,e=>seen.push([t,e instanceof FocusEvent,e.isTrusted,e.composed,e.cancelable,e.bubbles,"
        "e.view===window,e.detail].join()));"
        "$('a').focus();$('a').blur();"
        "is(seen.join('|'),'focus,true,true,true,false,false,true,0|focusin,true,true,true,false,true,true,0|"
        "blur,true,true,true,false,false,true,0|focusout,true,true,true,false,true,true,0','c16');"
        /* No on<type> property for focusin or focusout; their content
         * attributes run (Chrome 159, f9). */
        "is('onfocusin' in document.body,false,'no onfocusin');is('onfocusout' in window,false,'no onfocusout');"
        "globalThis.ran=[];$('a').setAttribute('onfocusin','ran.push(1)');$('a').setAttribute('onfocusout','ran.push(2)');"
        "$('b').focus();$('a').focus();$('b').focus();is(ran.join(),'1,2','f9 the attributes run');"
        "is(typeof $('a').onfocusin,'undefined','f9 no property');"
        "$('a').removeAttribute('onfocusin');$('a').removeAttribute('onfocusout');"
        /* d03: inside a shadow tree, the document sees the host. */
        "{const r=$('host').attachShadow({mode:'open'});r.innerHTML='<input id=inner>';const i=r.getElementById('inner');"
        "i.focus();is(document.activeElement,$('host'),'d03 document');is(r.activeElement,i,'d03 root');"
        "i.blur();is(r.activeElement,null,'d03 after');is(document.activeElement,document.body,'d03 document after');"
        /* f7 (Chrome 159): a root that does not delegate leaves its host
         * focusable as itself, by its tabindex, and gives nothing inside. */
        "$('host').focus();is(document.activeElement,document.body,'f7 a plain host');"
        "$('host').tabIndex=0;$('host').focus();is(document.activeElement,$('host'),'f7 a tabindex host');"
        "is(r.activeElement,null,'f7 nothing inside');$('host').blur();$('host').removeAttribute('tabindex')}"
        /* d04: a host whose root delegates focus gives it to its first
         * focusable element; a focus already inside stays. */
        "{const r=$('host2').attachShadow({mode:'open',delegatesFocus:true});r.innerHTML='<span>x</span><input id=i1><input id=i2>';"
        "$('host2').focus();is(r.activeElement,r.getElementById('i1'),'d04');"
        "r.getElementById('i2').focus();$('host2').focus();is(r.activeElement,r.getElementById('i2'),'d04 stays')}"
        /* f12 (Chrome 159): inertness is the flat tree's. An input slotted
         * under an inert wrapper in the shadow tree is not focused, one
         * under a plain wrapper is, and so is one in the default slot. */
        "{const h=document.createElement('div');h.innerHTML='<input id=s1 slot=s1><input id=s2 slot=s2><input id=s4>';"
        "document.body.appendChild(h);const r=h.attachShadow({mode:'open'});"
        "r.innerHTML='<div inert><slot name=s1></slot></div><div><slot name=s2></slot></div><slot></slot>';"
        "$('b').focus();$('s1').focus();is(document.activeElement,$('b'),'f12 inert wrapper');"
        "$('s2').focus();is(document.activeElement,$('s2'),'f12 plain wrapper');"
        "$('s4').focus();is(document.activeElement,$('s4'),'f12 default slot');h.remove();"
        /* A light child of an inert host that no slot takes is inert still. */
        "const k=document.createElement('div');k.setAttribute('inert','');k.innerHTML='<input id=s5>';document.body.appendChild(k);"
        "k.attachShadow({mode:'open'}).innerHTML='<div></div>';"
        "$('b').focus();$('s5').focus();is(document.activeElement,$('b'),'f12 unassigned under an inert host');k.remove()}"
        /* f13 and f14 (Chrome 159): the focus delegate walks its root's node
         * tree, autofocus first; a nested host answers through its root only
         * when that delegates, or as itself when focusable. */
        "{const at=()=>{let a=document.activeElement;while(a&&a.shadowRoot&&a.shadowRoot.activeElement)a=a.shadowRoot.activeElement;return a?a.id:'null'};"
        "const mk=(html,inner,d,light)=>{const h=document.createElement('div');h.innerHTML=light||'';document.body.appendChild(h);"
        "const o=h.attachShadow({mode:'open',delegatesFocus:true});o.innerHTML=html;"
        "if(inner)o.getElementById(inner[0]).attachShadow({mode:'open',delegatesFocus:d}).innerHTML=inner[1];return h};"
        "const t=(h,want,name)=>{$('b').focus();h.focus();is(at(),want,name);h.remove()};"
        "t(mk('<span id=na></span><input id=pa>',['na','<input id=ia>'],false),'pa','f13 a non-delegating host passed over');"
        "t(mk('<span id=nb></span><input id=pb>',['nb','<input id=ib>'],true),'ib','f13 a delegating host first');"
        "t(mk('<span id=nc tabindex=0></span><input id=pc>',['nc','<input id=ic>'],false),'nc','f13 a tabindex host is itself');"
        "t(mk('<span id=nd></span><input id=pd>',['nd','<input id=idd autofocus>'],false),'pd','f13 no autofocus through a plain root');"
        "t(mk('<input id=pe><input id=ae autofocus>'),'ae','f13 autofocus first');"
        "t(mk('<span id=nf></span><input id=pf>',['nf','<input id=xf><input id=af autofocus>'],true),'af','f13 autofocus in a nested delegate');"
        "t(mk('<input id=pg><span id=ng autofocus></span>',['ng','<input id=ig>'],true),'ig','f13 an autofocus host delegates');"
        "t(mk('<slot></slot><input id=ph>',null,false,'<input id=lh>'),'ph','f14 a slotted input is not reached')}",
        "focus: c16, d02, d03, d04, f12, f13, f14");
    fixture_free(&f);
    /* With the Modern Web off they are plain Events, and the steps the same. */
    f = focus_fixture(false);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "const log=[],field=id=>document.getElementById(id);"
        "for(const t of ['focus','blur','focusin','focusout'])"
        "document.addEventListener(t,e=>log.push(t+' '+e.target.id+' '+(typeof FocusEvent==='function'&&e instanceof FocusEvent)),true);"
        "field('a').focus();field('b').focus();"
        "assert(log.join('|')==='focus a false|focusin a false|blur a false|focusout a false|focus b false|focusin b false',"
        "'classic: '+log.join('|'));",
        "focus: the classic DOM");
    /* autofocus reflects as a boolean attribute in the classic DOM too. */
    dom_script(&f, STORAGE_ASSERT
        "const e=document.createElement('input');"
        "assert(e.autofocus===false,'unset: '+e.autofocus);"
        "e.autofocus=true;assert(e.autofocus===true&&e.getAttribute('autofocus')==='','set: '+e.getAttribute('autofocus'));"
        "e.setAttribute('autofocus','no');assert(e.autofocus===true,'any value is true');"
        "e.autofocus=false;assert(!e.hasAttribute('autofocus')&&e.autofocus===false,'cleared');",
        "focus: classic autofocus reflects");
    fixture_free(&f);
}

static void dom_focus_person_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG, "focus: the person's log");
    os64_html_node_t *root = f.document->document;
    const os64_html_node_t *a = native_id(root, "a"), *b = native_id(root, "b"), *plain = native_id(root, "plain");
    const os64_html_node_t *gone = native_id(root, "gone");
    os64_js_outcome_t out;
    bool ran = false;
    check(os64_dom_focus_at(f.binding, a, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && ran && os64_dom_focused(f.binding) == a,
          "focus: a person's move is a task, and the element is focused");
    check(os64_dom_focus_at(f.binding, a, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && !ran,
          "focus: a person's move that changes nothing runs no task");
    check(os64_dom_focus_at(f.binding, plain, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && !ran && os64_dom_focused(f.binding) == a,
          "focus: a person cannot focus what is not focusable");
    check(os64_dom_focus_at(f.binding, gone, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && ran && os64_dom_focused(f.binding) == gone,
          "focus: a person's press reached something on screen, so its style is not asked");
    (void)os64_dom_focus_at(f.binding, a, OS64_DOM_FOCUS_KEY, &ran, &out);
    /* p03: the person edited a, then Tab: change before blur. */
    focus_edited = "a";
    unsigned leaving = focus_commits_leaving, taking = focus_commits_taking;
    check(os64_dom_focus_at(f.binding, b, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && ran && os64_dom_focused(f.binding) == b,
          "focus: Tab to b");
    check(focus_commits_leaving == leaving + 1 && focus_commits_taking == taking + 1,
          "focus: the host is told the focus leaves a and takes b");
    focus_edited = NULL;
    dom_script(&f, STORAGE_ASSERT
        "is(take(),'focus a rel - act a|focusin a rel - act a|blur a rel gone act body|focusout a rel gone act body|"
        "focus gone rel a act gone|focusin gone rel a act gone|blur gone rel a act body|focusout gone rel a act body|"
        "focus a rel gone act a|focusin a rel gone act a|"
        "change a rel - act body|blur a rel b act body|focusout a rel b act body|focus b rel a act b|focusin b rel a act b',"
        "'p03');",
        "focus: the person's events, change before blur");
    check(os64_dom_focus_at(f.binding, a, OS64_DOM_FOCUS_LET_GO, &ran, &out) == OS64_JS_OK && !ran && os64_dom_focused(f.binding) == b,
          "focus: letting go of an element not focused changes nothing");
    check(os64_dom_focus_at(f.binding, b, OS64_DOM_FOCUS_LET_GO, &ran, &out) == OS64_JS_OK && ran && os64_dom_focused(f.binding) == NULL,
          "focus: a press on empty page lets the focused element go");
    /* Adopting the window's focus takes a focusable element without a
     * step or an event, and refuses one that is not focusable. */
    dom_script(&f, "take()", "focus: the log emptied before adopting");
    check(!os64_dom_focus_adopt(f.binding, plain) && os64_dom_focused(f.binding) == NULL,
          "focus: adopting what is not focusable is refused");
    check(os64_dom_focus_adopt(f.binding, a) && os64_dom_focused(f.binding) == a, "focus: adopting a focuses it");
    dom_script(&f, STORAGE_ASSERT "is(take(),'','adopt: no event');is(document.activeElement,$('a'),'adopt: a')",
               "focus: an adopted focus fires nothing");
    (void)os64_dom_focus_at(f.binding, a, OS64_DOM_FOCUS_LET_GO, &ran, &out);
    dom_script(&f, "take()", "focus: the log emptied");
    /* A script's blur commits too. */
    dom_script(&f, "document.getElementById('a').focus()", "focus: a script's focus");
    focus_edited = "a";
    dom_script(&f, STORAGE_ASSERT "take();$('a').blur();is(take(),'change a rel - act body|blur a rel - act body|focusout a rel - act body','blur commits')",
               "focus: a script's blur sends the change owed");
    focus_edited = NULL;
    fixture_free(&f);
}

/* A person's press (OS64_DOM_FOCUS_POINTER) and a label's activation. */
static void dom_focus_press_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG, "focus: the press's log");
    os64_html_node_t *root = f.document->document;
    const os64_html_node_t *a = native_id(root, "a"), *d = native_id(root, "d"), *ds = native_id(root, "ds");
    const os64_html_node_t *plain = native_id(root, "plain");
    os64_js_outcome_t out;
    bool ran = false;
    /* p08: a press on empty page with nothing focused does nothing. */
    check(os64_dom_focus_at(f.binding, plain, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK && !ran &&
          os64_dom_focused(f.binding) == NULL, "focus: p08 a press on empty page with nothing focused runs no task");
    (void)os64_dom_focus_at(f.binding, a, OS64_DOM_FOCUS_KEY, &ran, &out);
    /* p04: a press on a span inside a tabindex box focuses the box. */
    check(os64_dom_focus_at(f.binding, ds, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK && ran &&
          os64_dom_focused(f.binding) == d, "focus: p04 a press on a span focuses its tabindex box");
    check(os64_dom_focus_at(f.binding, ds, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK && !ran,
          "focus: a second press inside the focused box runs no task");
    /* p04 then: a press on what nothing focusable holds lets the box go,
     * and so does a press on no element. */
    check(os64_dom_focus_at(f.binding, plain, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK && ran &&
          os64_dom_focused(f.binding) == NULL, "focus: p04 a press on empty page lets the box go");
    (void)os64_dom_focus_at(f.binding, a, OS64_DOM_FOCUS_KEY, &ran, &out);
    check(os64_dom_focus_at(f.binding, NULL, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK && ran &&
          os64_dom_focused(f.binding) == NULL, "focus: a press on no element lets the field go");
    check(os64_dom_focus_at(f.binding, NULL, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_BAD_ARGUMENT && !ran,
          "focus: only a press may name no element");
    dom_script(&f, STORAGE_ASSERT
        "is(take(),'focus a rel - act a|focusin a rel - act a|blur a rel d act body|focusout a rel d act body|"
        "focus d rel a act d|focusin d rel a act d|blur d rel - act body|focusout d rel - act body|"
        "focus a rel - act a|focusin a rel - act a|blur a rel - act body|focusout a rel - act body','p04');"
        /* d05: label.click() focuses its control, and clicks it. */
        "$('b').focus();take();{let clicks=0;const c=()=>clicks++;$('a').addEventListener('click',c);"
        "$('lab').click();is(take(),'blur b rel a act body|focusout b rel a act body|focus a rel b act a|focusin a rel b act a','d05');"
        "is(document.activeElement,$('a'),'d05 after');is(clicks,1,'d05 the control clicked');"
        /* p09: a click on a field inside its label is the field's alone. */
        "const w=document.createElement('label');w.innerHTML='w <input id=w>';document.body.append(w);"
        "$('w').addEventListener('click',c);$('w').click();is(clicks,2,'p09 one click at the field');"
        /* f5 (Chrome 159): a click on a summary, on an audio or video with
         * controls, or on an img with usemap inside a label is its own; on
         * a video without controls, a plain img or an object with usemap it
         * is the label's, and on a hidden input too (f7). */
        "{const L=document.createElement('label');document.body.append(L);"
        "const k=document.createElement('input');L.append(k);let n=0;k.addEventListener('click',()=>n++);"
        "for(const [h,own] of [['<details><summary>s</summary></details>',1],['<audio controls></audio>',1],"
        "['<video controls></video>',1],['<img usemap=#m>',1],['<video></video>',0],['<img>',0],"
        "['<object usemap=#m></object>',0],['<input type=hidden>',0]]){const s=document.createElement('span');s.innerHTML=h;L.prepend(s);"
        "const t=s.querySelector('summary')||s.firstChild;const was=n;t.click();"
        "is(n-was,own?0:1,'f5 '+h);s.remove()}L.remove()}"
        /* f10 (Chrome 159): a label with no control has no activation, so
         * a click on it is the submit button's around it. */
        "{const fm=document.createElement('form');document.body.append(fm);let sent=0;"
        "fm.addEventListener('submit',e=>{e.preventDefault();sent++});"
        "fm.innerHTML='<button><label id=nl>s</label></button>';$('nl').click();is(sent,1,'f10 the submit button');fm.remove()}"
        /* A label whose click is cancelled does nothing. */
        "$('b').focus();take();const stop=e=>e.preventDefault();$('lab').addEventListener('click',stop);$('lab').click();"
        "is(document.activeElement,$('b'),'a cancelled label click');is(clicks,2,'no click at its control');"
        "$('lab').removeEventListener('click',stop)}",
        "focus: p04, d05, p09");
    fixture_free(&f);
    /* With the Modern Web off, label.click() focuses its control too. */
    f = focus_fixture(false);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "let focused=0;document.getElementById('a').addEventListener('focus',()=>focused++);"
        "document.getElementById('lab').click();assert(focused===1,'classic d05');",
        "focus: the classic label");
    fixture_free(&f);
}

/* A blur listener that takes both elements out of the tree, the one left
 * and the one the focus was going to (a delegate, and a person's field no
 * wrapper holds): the steps hold both to their end, and nothing is
 * focused after. */
static void dom_focus_detach_case(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    focus_asks_focus = focus_asks_blur = 0;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG
        "{const box=document.createElement('div');document.body.appendChild(box);"
        "box.innerHTML='<input id=left><div id=dhost></div>';"
        "$('dhost').attachShadow({mode:'open',delegatesFocus:true}).innerHTML='<input>';"
        "$('left').focus();take();"
        "$('left').addEventListener('blur',()=>{box.textContent=''});"
        "let out=0;$('left').addEventListener('focusout',()=>out++);"
        "$('dhost').focus();is(out,1,'detached: its focusout at the element');"
        "is(document.activeElement,document.body,'detached: nothing focused');"
        /* The log listens at the document: the blur is heard there before
         * its listener detaches the box, the focusout's path no longer
         * reaches it. */
        "is(take(),'blur left rel dhost act body','detached: the blur, and nothing at the shadow input')}",
        "focus: a blur listener detaches both elements");
    check(focus_asks_focus == 1 && focus_asks_blur == 1, "focus: the detached move asks the host to let go");
    /* The host's wrapper held that delegate's unit. A person's move to a
     * field neither it nor its box has a wrapper for leaves the steps' own
     * hold the one keeping it while the blur listener takes it out (and
     * between the events, whose relatedTarget wrapper is let go). */
    dom_script(&f, STORAGE_ASSERT
        "{const box=document.createElement('div');box.id='pbox';box.innerHTML='<input id=pto>';document.body.appendChild(box)}"
        "$('a').focus();$('a').addEventListener('blur',()=>$('pbox').remove(),{once:true});take();",
        "focus: a field a person will move to, which no wrapper holds");
    const os64_html_node_t *to = native_id(f.document->document, "pto");
    os64_js_outcome_t out;
    bool ran = false;
    check(to != NULL && os64_dom_focus_at(f.binding, to, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && ran &&
          os64_dom_focused(f.binding) == NULL, "focus: a person's move to a field its blur listener took out focuses nothing");
    dom_script(&f, STORAGE_ASSERT "is(take(),'blur a rel pto act body|focusout a rel pto act body','unheld: the two events at a')",
               "focus: the person's move to a field taken out");
    /* `change` names no relatedTarget, so while its listeners run the
     * steps' hold is the only one on a field nothing has wrapped yet: one
     * that takes the field out must leave the blur's relatedTarget a live
     * node, not a freed one. */
    focus_edited = "a";
    dom_script(&f, STORAGE_ASSERT
        "{const cw=document.createElement('div');document.body.appendChild(cw);cw.innerHTML='<input id=cto>';"
        "$('a').focus();$('a').addEventListener('change',()=>{cw.textContent=''},{once:true});take()}",
        "focus: a field a change listener will take out");
    to = native_id(f.document->document, "cto");
    ran = false;
    check(to != NULL && os64_dom_focus_at(f.binding, to, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && ran &&
          os64_dom_focused(f.binding) == NULL, "focus: a person's move to a field its change listener took out focuses nothing");
    focus_edited = NULL;
    dom_script(&f, STORAGE_ASSERT
        "is(take(),'change a rel - act body|blur a rel cto act body|focusout a rel cto act body','unheld: change, then the two events at a')",
        "focus: the person's move to a field a change listener took out");
    fixture_free(&f);
}

/* b01 to b03 (Chrome 159): host.blur() lets the focus go when it stands
 * inside the host's shadow tree, the root delegating (b01) or not (b02):
 * blur and focusout at the shadow element (seen at the document as the
 * host), nothing focused, and the host asked to let it go; with the focus
 * elsewhere it does nothing (b03). */
static void dom_focus_host_blur_case(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG
        "{const box=document.createElement('div');document.body.appendChild(box);"
        "box.innerHTML='<div id=dh></div><div id=nh></div><input id=away>';"
        "const din=$('dh').attachShadow({mode:'open',delegatesFocus:true});din.innerHTML='<input id=di>';"
        "const nin=$('nh').attachShadow({mode:'open'});nin.innerHTML='<input id=ni>';"
        "let heard='';din.getElementById('di').addEventListener('blur',()=>heard+='di ');"
        "nin.getElementById('ni').addEventListener('blur',()=>heard+='ni ');"
        "$('dh').focus();take();$('dh').blur();"
        "is(take(),'blur dh rel - act body|focusout dh rel - act body','b01');"
        "is(document.activeElement,document.body,'b01 nothing focused');"
        "nin.getElementById('ni').focus();take();$('nh').blur();"
        "is(take(),'blur nh rel - act body|focusout nh rel - act body','b02');"
        "is(document.activeElement,document.body,'b02 nothing focused');is(heard,'di ni ','b01 b02 at the shadow input');"
        "$('away').focus();take();$('dh').blur();$('nh').blur();"
        "is(take(),'','b03');is(document.activeElement,$('away'),'b03 the focus stays')}",
        "focus: b01, b02, b03");
    check(focus_asks_blur == 2, "focus: host.blur() asks the host to let the focus go");
    fixture_free(&f);
}

/* A person's press at `id`, down then up, as the window sends it. */
static void focus_press_native(DomFixture *f, const char *id)
{
    for (int i = 0; i < 2; i++) {
        os64_dom_pointer_sample_t sample = {.action = i == 0 ? OS64_DOM_POINTER_DOWN : OS64_DOM_POINTER_UP,
            .hit = native_id(f->document->document, id),
            .event = {.client_x = 10.0/3, .client_y = 20.0/3, .button = 0, .buttons = i == 0 ? 1 : 0}};
        os64_js_outcome_t out;
        check(os64_dom_pointer_dispatch(f->binding, &sample, NULL, NULL, NULL, &out) == OS64_JS_OK,
              "focus: a person's press completes");
    }
}

/* p10 (Chrome 159): a label's control hears the click the label heard. A
 * person's press on a label is trusted at its control too, with the
 * label's detail, place, pointerType (f8) and sourceCapabilities (S14,
 * kit frames-f3/click ITEM8_STATE.md), and a labelled submit's navigation is the
 * person's; label.click()'s is untrusted at the control, and its
 * navigation the page's. The submit either makes is trusted (kit
 * frames-f3/click, chrome_c1_submit.txt), which is why the navigation's
 * activation is never read from the submit event's trust. */
static void dom_focus_label_origin_case(void)
{
    for (int person = 1; person >= 0; person--) {
        DomFixture f = focus_fixture(true);
        if (!fixture_ready(&f)) return;
        dom_script(&f, STORAGE_ASSERT
            "{const box=document.createElement('div');document.body.appendChild(box);"
            "box.innerHTML='<form action=next.html><label id=ls for=sb>send</label><button id=sb>go</button></form>"
            "<label id=lc>box <input id=cb type=checkbox></label>';"
            "globalThis.heard=[];const say=e=>e.isTrusted+' '+e.detail+' '+Math.round(e.clientX*3)+' '+e.button+' '+"
            "(e.pointerType||'none')+' '+(e.sourceCapabilities?'caps':'null');"
            "for(const id of ['ls','sb','lc','cb'])document.getElementById(id).addEventListener('click',"
            "e=>{if(e.target.id===id)heard.push(id+' '+say(e))});"
            "globalThis.subs=[];document.addEventListener('submit',e=>subs.push(e.isTrusted+' '+e.composed))}",
            "p10: the page");
        if (person) {
            focus_press_native(&f, "lc");
            focus_press_native(&f, "ls");
        } else {
            dom_script(&f, "document.getElementById('lc').click();document.getElementById('ls').click()",
                       "p10: label.click()");
        }
#define P10_CHECK(want) STORAGE_ASSERT "const want='" want "';" \
            "assert(heard.join('|')===want,'p10 heard '+heard.join('|'));" \
            "assert(document.getElementById('cb').checked,'p10 the box checked');" \
            "assert(document.activeElement===document.getElementById('sb'),'p10 the submit focused');" \
            "assert(subs.join()==='true true','p10 the submission trusted and composed: '+subs)"
        if (person)
            dom_script(&f, P10_CHECK("lc true 1 10 0 mouse caps|cb true 1 10 0 mouse caps|ls true 1 10 0 mouse caps|"
                                     "sb true 1 10 0 mouse caps"),
                       "p10: a person's press on a label is the person's at its control");
        else
            dom_script(&f, P10_CHECK("lc false 0 0 0 none null|cb false 0 0 0 none null|ls false 0 0 0 none null|"
                                     "sb false 0 0 0 none null"),
                       "p10: label.click() is the script's at its control");
#undef P10_CHECK
        os64_dom_navigation_t ask;
        bool asked = os64_dom_take_navigation(f.binding, &ask);
        check(asked && ask.kind == OS64_DOM_NAVIGATE_SUBMIT && ask.user_activated == (person != 0),
              person ? "p10: a labelled submit's navigation is the person's"
                     : "p10: label.click()'s submission is the page's");
        if (asked) {
            if (ask.node != NULL) os64_html_release(f.document, ask.node);
            if (ask.submitter != NULL) os64_html_release(f.document, ask.submitter);
            if (ask.blob != NULL) os64_dom_blob_release(ask.blob);
        }
        fixture_free(&f);
    }
}

/* sourceCapabilities on focus events (kit frames-f3/click ITEM8_STATE.md,
 * Chrome 159): a person's move carries the window's object (S5'); a
 * script's focus() and blur(), a listener's focus() inside a person's
 * move, and a label's activation carry null (S15); the window's own
 * focus is a plain Event (S6), and the element focus it gives back
 * carries null; a person's press on a label carries the object at the
 * label and at its control (S14). */
static void dom_focus_caps_case(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG
        "globalThis.caps=[];const cn=c=>c===null?'null':c===undefined?'undef':"
        "(c instanceof InputDeviceCapabilities?'idc':'other');"
        "globalThis.objs=new Set();"
        "for(const t of ['focus','blur','focusin','focusout'])document.addEventListener(t,e=>{"
        "caps.push(t+' '+name(e.target)+' '+cn(e.sourceCapabilities));if(e.sourceCapabilities)objs.add(e.sourceCapabilities)},true);"
        "window.addEventListener('focus',e=>{if(!(e.target instanceof Node))caps.push('wfocus '+('sourceCapabilities' in e))});"
        "window.addEventListener('blur',e=>{if(!(e.target instanceof Node))caps.push('wblur '+('sourceCapabilities' in e))});"
        "globalThis.takec=()=>{const s=caps.join('|');caps.length=0;return s};",
        "caps: the page");
    const os64_html_node_t *a = native_id(f.document->document, "a");
    const os64_html_node_t *b = native_id(f.document->document, "b");
    bool ran = false;
    os64_js_outcome_t out;
    check(os64_dom_focus_at(f.binding, a, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && ran,
          "caps: a key's move focuses a");
    check(os64_dom_focus_at(f.binding, b, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK && ran,
          "caps: a press moves to b");
    dom_script(&f, STORAGE_ASSERT
        "is(takec(),'focus a idc|focusin a idc|blur a idc|focusout a idc|focus b idc|focusin b idc','a person moves');"
        "is(objs.size,1,'one object a window');"
        "const c=[...objs][0];is(c.firesTouchEvents,false,'not touch');",
        "caps: a person's move carries the window's object (S5')");
    dom_script(&f, STORAGE_ASSERT
        "$('a').focus();$('a').blur();"
        "is(takec(),'blur b null|focusout b null|focus a null|focusin a null|blur a null|focusout a null','script');"
        "$('b').addEventListener('focus',()=>$('a').focus(),{once:true});",
        "caps: a script's focus() and blur() carry null (S15)");
    check(os64_dom_focus_at(f.binding, b, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && ran,
          "caps: a key's move to b");
    dom_script(&f, STORAGE_ASSERT
        "is(takec(),'focus b idc|blur b null|focusout b null|focus a null|focusin a null',"
        "'a listener focus() inside a person move');",
        "caps: a listener's focus() inside a person's move carries null");
    check(os64_dom_window_focus(f.binding, false, &ran, &out) == OS64_JS_OK, "caps: the window loses focus");
    check(os64_dom_window_focus(f.binding, true, &ran, &out) == OS64_JS_OK, "caps: the window gains focus");
    /* The window's own pair is the host's to send, at the window. */
    for (int i = 0; i < 2; i++) {
        os64_dom_event_t own = {.type = i ? "focus" : "blur", .kind = OS64_DOM_EVENT_FOCUS};
        check(os64_dom_dispatch(f.binding, NULL, &own, NULL, &out) == OS64_JS_OK, "caps: the window's own event");
    }
    dom_script(&f, STORAGE_ASSERT
        "const s=takec();assert(s.includes('wblur false')&&s.includes('wfocus false'),'window: '+s);"
        "assert(s.includes('blur a null')&&s.includes('focus a null'),'the element pair fired, null: '+s);"
        "assert(!s.includes('idc'),'the window pair carries none: '+s);",
        "caps: the window's own focus is a plain Event, its element pair null (S6)");
    check(os64_dom_focus_at(f.binding, b, OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK && ran,
          "caps: a key's move to b again");
    dom_script(&f, STORAGE_ASSERT "takec();$('lab').click();"
        "is(takec(),'blur b null|focusout b null|focus a null|focusin a null','label.click()');",
        "caps: a label's activation carries null (S15)");
    fixture_free(&f);
}

/* f15 (Chrome 159): a person's press skips the rendered test for the
 * element the hit named and for nothing reached from it. The fixture's
 * style provider hides by `data-hidden` (with its subtree), makes an
 * element alone invisible by `data-invisible` and `display: contents` by
 * `data-contents`. A press on a delegating host focuses the first input of
 * its root that is shown, through a nested delegating host and past a
 * hidden autofocus input; a press on a span whose tabindex box is
 * invisible or display:contents focuses nothing, and neither does a
 * script's focus() on the latter; a press on the hidden input itself,
 * which the hit named, focuses it. */
static void dom_focus_press_reached_case(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG
        "function mk(id,inner){const h=document.createElement('div');h.id=id;document.body.append(h);"
        "h.attachShadow({mode:'open',delegatesFocus:true}).innerHTML=inner;return h}"
        "mk('pa','<input id=x data-hidden><input id=v>');mk('pb','<input id=x data-invisible><input id=v>');"
        "mk('pc','<div id=n></div>').shadowRoot.getElementById('n').attachShadow({mode:'open',delegatesFocus:true})"
        ".innerHTML='<input id=x data-hidden><input id=v>';"
        "mk('pf','<input id=x autofocus data-hidden><input id=v>');"
        "document.body.insertAdjacentHTML('beforeend','<div id=pd tabindex=0 data-invisible><span id=pds>s</span></div>"
        "<input id=ph data-hidden><div id=pe tabindex=0 data-contents><span id=pes>s</span></div>');"
        /* f15 E: a display:contents box is no focusable area for a script. */
        "$('b').focus();$('pe').focus();is(document.activeElement,$('b'),'f15 E script');"
        "globalThis.deep=()=>{let a=document.activeElement,s=(a&&a.id)||'-';"
        "while(a&&a.shadowRoot&&a.shadowRoot.activeElement){a=a.shadowRoot.activeElement;s+='>'+a.id}return s}",
        "focus: f15's page");
    os64_html_node_t *root = f.document->document;
    static const struct { const char *at, *want, *name; } rows[] = {
        {"pa", "pa>v", "focus: f15 A a press on a delegating host passes its display:none first input"},
        {"pb", "pb>v", "focus: f15 B a press on a delegating host passes its visibility:hidden first input"},
        {"pc", "pc>n>v", "focus: f15 C a press passes a hidden input through a nested delegating host"},
        {"pf", "pf>v", "focus: f15 F a press passes a hidden autofocus input"},
        {"pds", "-", "focus: f15 D a press on a visible child of an invisible tabindex box focuses nothing"},
        {"pes", "-", "focus: f15 E a press on a child of a display:contents tabindex box focuses nothing"},
        {"ph", "ph", "focus: a press on a hidden input focuses it, since the hit named it"},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        os64_js_outcome_t out;
        bool ran = false;
        const os64_html_node_t *at = native_id(root, rows[i].at);
        char code[256];
        (void)os64_dom_focus_at(f.binding, NULL, OS64_DOM_FOCUS_POINTER, &ran, &out);
        check(at != NULL && os64_dom_focus_at(f.binding, at, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK,
              rows[i].name);
        snprintf(code, sizeof(code), STORAGE_ASSERT "is(deep(),'%s','%s')", rows[i].want, rows[i].at);
        dom_script(&f, code, rows[i].name);
    }
    fixture_free(&f);
}

/* FOCUS.md § 2's table where it was settled by Chrome 159's f16 page: an
 * editing host is read through inherited editability (E1 to E11), an area
 * through the picture its map is used by (A1 to A13), canvas fallback
 * through its canvas (F1), and a disabled fieldset keeps its tabindex (D9,
 * D10). Each row is put in a box of its own, `x` the element asked about,
 * `o` an outer editing host. */
static void dom_focus_table_case(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG
        "const box=document.createElement('div');box.id='tbl';document.body.append(box);"
        "globalThis.IMG='<img usemap=#m1>';globalThis.AREA='<map name=m1><area id=x href=#a></map>';"
        "globalThis.deep=()=>{let a=document.activeElement,s=(a&&a.id)||'-';"
        "while(a&&a.shadowRoot&&a.shadowRoot.activeElement){a=a.shadowRoot.activeElement;s+='>'+a.id}return s};"
        "globalThis.put=html=>{$('a').focus();box.innerHTML=html;};"
        "globalThis.tried=(html,want,m)=>{put(html);const x=$('x')||$('o').shadowRoot.getElementById('x');"
        "x.focus();is(deep(),want,m)};"
        "tried('<div id=o contenteditable><div><span id=x contenteditable>t</span></div></div>','a','f16 E1');"
        "tried('<div id=o contenteditable><div contenteditable=false><span id=x contenteditable>t</span></div></div>','x','f16 E2');"
        "tried('<div id=o contenteditable><div contenteditable=bogus><span id=x contenteditable>t</span></div></div>','a','f16 E3');"
        "tried('<div id=o contenteditable><div><div><div><span id=x contenteditable>t</span></div></div></div></div>','a','f16 E4');"
        "tried('<div id=o contenteditable><div contenteditable=\"\"><span id=x contenteditable>t</span></div></div>','a','f16 E5');"
        "put('<div id=o contenteditable>h</div>');$('o').attachShadow({mode:'open'}).innerHTML='<span id=x contenteditable>s</span>';"
        "$('o').shadowRoot.getElementById('x').focus();is(deep(),'o>x','f16 E6');"
        "tried('<div id=o contenteditable=plaintext-only><div><span id=x contenteditable>t</span></div></div>','a','f16 E7');"
        "tried('<div id=o contenteditable><div contenteditable=false><div><span id=x contenteditable>t</span></div></div></div>','x','f16 E8');"
        "tried('<div id=o contenteditable><p id=x>t</p></div>','a','f16 E9');"
        "tried('<div id=o contenteditable=false><span id=x contenteditable>t</span></div>','x','f16 E10');"
        "tried('<svg><g contenteditable=true><foreignObject><span id=x contenteditable>t</span></foreignObject></g></svg>','x',"
        "'f16 E11');"
        "tried(IMG+AREA,'x','f16 A1');"
        "tried('<img usemap=#m1 data-hidden>'+AREA,'a','f16 A2');"
        "tried(AREA,'a','f16 A3');"
        "tried('<img usemap=#m1 data-invisible>'+AREA,'a','f16 A4');"
        "tried('<object usemap=#m1></object>'+AREA,'a','f16 A5');"
        "tried(IMG+'<map id=m1><area id=x href=#a></map>','x','f16 A6');"
        "tried('<img usemap=#M1>'+AREA,'a','f16 A7');"
        "tried(IMG+'<map name=m1><area href=#b></map>'+AREA,'x','f16 A8');"
        "tried(IMG+'<map name=m1><area id=x></map>','a','f16 A10');"
        "tried('<div data-hidden>'+AREA+'</div>'+IMG,'x','f16 A11');"
        "tried('<img usemap=m1>'+AREA,'a','f16 A12');"
        "tried('<div inert>'+IMG+'</div>'+AREA,'a','f16 A13');"
        "tried('<img usemap=#m1 data-hidden><img usemap=#m1>'+AREA,'a','the first picture using the map decides');"
        "tried('<canvas data-replaced><button id=x>b</button></canvas>','x','f16 F1');"
        "tried('<canvas data-replaced data-hidden><button id=x>b</button></canvas>','a','fallback of a canvas not rendered');"
        "tried('<canvas data-replaced><button id=x disabled>b</button></canvas>','a','disabled fallback');"
        "tried('<fieldset id=x disabled tabindex=0>f</fieldset>','x','f16 D9');"
        "tried('<fieldset disabled><fieldset id=x tabindex=0>f</fieldset></fieldset>','x','f16 D10');"
        "tried('<fieldset disabled><input id=x></fieldset>','a','f16 D4');",
        "focus: f16's table");
    /* A press on a nested editable element climbs to the host round it
     * (f16 E1, E3); one on a host inside `false` is that host's (E2). */
    static const struct { const char *html, *want, *name; } presses[] = {
        {"<div id=o contenteditable><div><span id=x contenteditable>t</span></div></div>", "o", "focus: f16 E1 press"},
        {"<div id=o contenteditable><div contenteditable=bogus><span id=x contenteditable>t</span></div></div>", "o",
         "focus: f16 E3 press"},
        {"<div id=o contenteditable><div contenteditable=false><span id=x contenteditable>t</span></div></div>", "x",
         "focus: f16 E2 press"},
    };
    for (size_t i = 0; i < sizeof(presses) / sizeof(presses[0]); i++) {
        char code[512];
        snprintf(code, sizeof(code), STORAGE_ASSERT "put('%s')", presses[i].html);
        dom_script(&f, code, presses[i].name);
        os64_js_outcome_t out;
        bool ran = false;
        const os64_html_node_t *at = native_id(f.document->document, "x");
        check(at != NULL && os64_dom_focus_at(f.binding, at, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK,
              presses[i].name);
        snprintf(code, sizeof(code), STORAGE_ASSERT "is(deep(),'%s','%s')", presses[i].want, presses[i].name);
        dom_script(&f, code, presses[i].name);
    }
    fixture_free(&f);
}

/* THE STATE BITS (FOCUS.md § 6, the design state's B, C, E and J rows):
 * what :focus, :focus-visible and :focus-within match after each kind of
 * move, read in the events (E) and after them, with the window's focus
 * taken away and given back (J), and the removal fixup (c14, c15) and the
 * focus step (a01 to a03) that clear them. `st` spells an element's three
 * answers as F, V and W. */
#define FOCUS_STATE \
    "globalThis.st=x=>{const e=typeof x==='string'?$(x):x;" \
    "return (e.matches(':focus')?'F':'')+(e.matches(':focus-visible')?'V':'')+(e.matches(':focus-within')?'W':'')};" \
    "globalThis.hear=e=>{for(const t of ['blur','focusout'])e.addEventListener(t,v=>" \
    "log.push(t+' '+name(v.target)+' rel '+name(v.relatedTarget)+' act '+name(document.activeElement)),{once:true})};"

static void focus_state_press(DomFixture *f, const char *id)
{
    os64_js_outcome_t out;
    bool ran = false;
    const os64_html_node_t *at = id != NULL ? native_id(f->document->document, id) : NULL;
    check((id == NULL || at != NULL) &&
          os64_dom_focus_at(f->binding, at, OS64_DOM_FOCUS_POINTER, &ran, &out) == OS64_JS_OK, "focus state: a press");
}

static void focus_state_window(DomFixture *f, bool has, const char *name)
{
    os64_js_outcome_t out;
    bool ran = false;
    check(os64_dom_window_focus(f->binding, has, &ran, &out) == OS64_JS_OK, name);
}

static void focus_state_step(DomFixture *f, bool want_ran, const char *name)
{
    os64_js_outcome_t out;
    bool ran = false;
    check(os64_dom_focus_step(f->binding, &ran, &out) == OS64_JS_OK && ran == want_ran, name);
}

static void dom_focus_state_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG FOCUS_STATE
        "is(st('a')+st(document.body),'','b00');"
        "$('a').focus();is(st('a'),'FVW','b08 the field');is(st(document.body),'W','b08 its chain');"
        "is(st(document.documentElement),'W','b08 the root');is(st('b'),'','b08 another field');"
        /* E: a's bits are gone in its blur, the shared body keeps W (e02);
         * b's are set in its focus (e01). */
        "globalThis.seen=[];"
        "$('a').addEventListener('blur',()=>seen.push('blur a '+st('a')+' body '+st(document.body)),{once:true});"
        "$('b').addEventListener('focus',()=>seen.push('focus b '+st('b')),{once:true});"
        "$('b').focus();is(seen.join('|'),'blur a  body W|focus b FVW','e01 e02');"
        "is(st('a')+'/'+st('b'),'/FVW','after the move');"
        /* e03: a blur that reaches nothing clears the chain before it. */
        "seen=[];$('b').addEventListener('blur',()=>seen.push('body '+st(document.body)),{once:true});"
        "$('b').blur();is(seen.join(),'body ','e03');is(st(document.body)+st(document.documentElement),'','e03 after');"
        /* b13, b13b, b12: the option decides. */
        "$('d').focus({focusVisible:false});is(st('d'),'FW','b13 a box');"
        "$('a').focus({focusVisible:false});is(st('a'),'FW','b13b a field');"
        "$('b').focus({focusVisible:true});is(st('b'),'FVW','b12');"
        "$('b').blur();"
        /* FocusOptions is read as a dictionary. */
        "let threw=false;try{$('a').focus(5)}catch(e){threw=e instanceof TypeError}is(threw,true,'a number is no FocusOptions');"
        "threw=false;try{$('a').focus({get focusVisible(){throw new RangeError('x')}})}catch(e){threw=e instanceof RangeError}"
        "is(threw,true,'a getter throws through');is(document.activeElement,document.body,'and nothing moved');",
        "focus state: script moves, the events' order and the option");
    /* C: a press shows the ring on what takes typing only, and makes a
     * script's next focus() show none until a key comes. */
    focus_state_press(&f, "btn");
    dom_script(&f, STORAGE_ASSERT "is(st('btn'),'FW','b04 a button');$('b').focus();is(st('b'),'FW','b11b');",
               "focus state: a press on a button");
    focus_state_press(&f, "a");
    dom_script(&f, STORAGE_ASSERT "is(st('a'),'FVW','b03 a field');$('b').focus();is(st('b'),'FW','b11');",
               "focus state: a press on a field");
    focus_state_press(&f, "d");
    dom_script(&f, STORAGE_ASSERT "is(st('d'),'FW','b06 a box');", "focus state: a press on a box");
    os64_dom_key_seen(f.binding);
    dom_script(&f, STORAGE_ASSERT "is(st('d'),'FVW','m10 the key rings the box');$('b').focus();"
               "is(st('b'),'FVW','b25 a key since');",
               "focus state: a key after a press");
    /* m10: a press that focuses nothing leaves the flag as the last focus
     * made it: a press's (no ring), or a key's (b09, a ring). */
    focus_state_press(&f, "link");
    focus_state_press(&f, NULL);
    dom_script(&f, STORAGE_ASSERT "is(st('link'),'','a press on nothing');$('b').focus();"
               "is(st('b'),'FW','m10 a press on nothing after a press keeps the flag');$('b').blur();",
               "focus state: a press on nothing after a press");
    os64_dom_key_seen(f.binding);
    focus_state_press(&f, NULL);
    dom_script(&f, STORAGE_ASSERT "$('b').focus();is(st('b'),'FVW','b09 a press on nothing after a key');",
               "focus state: a press on nothing");
    /* m10: a key shows the ring on a pressed button where it stands. */
    focus_state_press(&f, "btn");
    dom_script(&f, STORAGE_ASSERT "is(st('btn'),'FW','m10 a pressed button');", "focus state: a pressed button");
    os64_dom_key_seen(f.binding);
    dom_script(&f, STORAGE_ASSERT "is(st('btn'),'FVW','m10 a key rings it');$('btn').blur();",
               "focus state: a key after a press rings the button");
    /* m10: a press on the element a key focused keeps the key's flag. */
    os64_js_outcome_t kout;
    bool kran = false;
    check(os64_dom_focus_at(f.binding, native_id(f.document->document, "btn"), OS64_DOM_FOCUS_KEY, &kran, &kout) == OS64_JS_OK,
          "focus state: a key move to the button");
    focus_state_press(&f, "btn");
    dom_script(&f, STORAGE_ASSERT "is(st('btn'),'FVW','m10 pressed again, still ringed');$('d').focus();"
               "is(st('d'),'FVW','m10 a script after it rings');$('d').blur();",
               "focus state: a press on the element already focused");
    focus_state_press(&f, "ta");
    dom_script(&f, STORAGE_ASSERT "is(st('ta'),'FVW','a press on a textarea');", "focus state: a textarea");
    /* An input whose type is not a text state takes no typing: no ring. */
    focus_state_press(&f, "radio");
    dom_script(&f, STORAGE_ASSERT "is(st('radio'),'FW','a press on a radio button');", "focus state: a radio button");
    focus_state_press(&f, "lab");
    dom_script(&f, STORAGE_ASSERT "is(document.activeElement,document.body,'a press on a label lets the focus go');",
               "focus state: a press on a label");
    focus_state_press(&f, "btn");
    dom_script(&f, STORAGE_ASSERT "$('lab').click();is(st('a'),'FVW','b07 the label gives its field the ring');$('a').blur();",
               "focus state: a label after a press");
    os64_js_outcome_t out;
    bool ran = false;
    check(os64_dom_focus_at(f.binding, native_id(f.document->document, "btn"), OS64_DOM_FOCUS_KEY, &ran, &out) == OS64_JS_OK,
          "focus state: a key move");
    dom_script(&f, STORAGE_ASSERT "is(st('btn'),'FVW','b01 Tab');$('btn').blur();", "focus state: a key move shows it");
    /* B's shadow rows. */
    dom_script(&f, STORAGE_ASSERT
        "{const r=$('host').attachShadow({mode:'open'});r.innerHTML='<p id=w><input id=in></p>';"
        "const inner=r.getElementById('in');inner.focus();"
        "is(st(inner),'FVW','b14 inside');is(st('host'),'FW','b14 the host');is(st(r.getElementById('w')),'W','b14 the wrapper');"
        "const r2=$('host2').attachShadow({mode:'open',delegatesFocus:true});r2.innerHTML='<input id=del>';"
        "$('host2').focus();is(st(r2.getElementById('del')),'FVW','b15 the delegate');is(st('host2'),'FW','b15 the host');"
        "is(st('host'),'','b15 the old host let go');"
        "const s=document.createElement('div');s.id='sh';document.body.append(s);"
        "s.attachShadow({mode:'open'}).innerHTML='<span id=wrap><slot></slot></span>';"
        "s.innerHTML='<input id=slotted>';$('slotted').focus();"
        "const slot=s.shadowRoot.querySelector('slot');is(st(slot),'W','b16 the slot');"
        "is(st(s.shadowRoot.getElementById('wrap')),'W','b16 the wrapper');is(st('sh'),'W','b16 the host: no :focus');"
        "$('slotted').blur();is(st(slot)+st('sh'),'','b16 let go');"
        "const fr=document.createElement('iframe');fr.id='fr';document.body.append(fr);fr.focus();"
        "is(st('fr'),'W','b20 an iframe holds :focus-within alone');fr.blur();fr.remove();}",
        "focus state: shadow trees, slots and an iframe");
    /* J: without the window's focus, W alone and no events.
     * BUILT FROM THE MIRROR, CAPTURE OWED: the loss with an element
     * focused ("the loss" below) is j04's gain mirrored; a windowed
     * Chrome's answer for the loss has not been captured (FOCUS.md § 1). */
    focus_state_window(&f, false, "focus state: the window loses the focus with nothing focused");
    dom_script(&f, STORAGE_ASSERT "take();$('a').focus();is(take(),'','j03 no events');"
               "is(document.activeElement,$('a'),'j01 active');is(st('a'),'W','j01');",
               "focus state: a focus without the window's");
    focus_state_window(&f, true, "focus state: the window gains the focus");
    dom_script(&f, STORAGE_ASSERT "is(take(),'focus a rel - act a|focusin a rel - act a','j04');is(st('a'),'FVW','j02');",
               "focus state: the gain");
    focus_state_window(&f, false, "focus state: the window loses the focus");
    dom_script(&f, STORAGE_ASSERT "is(take(),'blur a rel - act a|focusout a rel - act a','the loss, j04 mirrored');"
               "is(st('a'),'W','the loss keeps W');",
               "focus state: the loss");
    focus_state_window(&f, true, "focus state: the window gains it back");
    /* c14, c15: a script's removal or move of the focused element. */
    dom_script(&f, STORAGE_ASSERT
        "take();const a=$('a');const parent=a.parentNode,next=a.nextSibling;hear(a);"
        "a.addEventListener('blur',()=>seen.push('in blur '+st(a)),{once:true});seen=[];a.remove();"
        "is(document.activeElement,document.body,'c14 at once');"
        "is(take(),'blur a rel - act body|focusout a rel - act body','c14 the events');"
        "is(seen.join(),'in blur ','c14 its :focus already false');"
        "is(st(a)+st(document.body)+st(document.documentElement),'','c14 every bit cleared');"
        "parent.insertBefore(a,next);"
        "$('b').focus();take();document.body.append($('b'));"
        "is(document.activeElement,document.body,'c15 at once');is(take(),'blur b rel - act body|focusout b rel - act body','c15');"
        "is(st('b')+st(document.body),'','c15 cleared');"
        /* A removal of what holds the focus, an ancestor. */
        "const box=document.createElement('div');box.innerHTML='<input id=inbox>';document.body.append(box);"
        "$('inbox').focus();take();hear($('inbox'));box.remove();is(take(),'blur inbox rel - act body|focusout inbox rel - act body','an ancestor removed');"
        "is(st(box)+st(document.body),'','an ancestor removed: cleared');"
        /* A removal that is not the focus's changes nothing. */
        "$('c').focus();take();$('plain').remove();is(take(),'','another removal');is(st('c'),'FVW','another removal keeps it');",
        "focus state: the removal fixup");
    /* a01 to a03: the focus step lets go of what is no longer focusable,
     * not before. */
    focus_state_step(&f, false, "focus state: the step with the focus still focusable runs nothing");
    focus_state_step(&f, false, "focus state: a step at the same version asks nothing");
    dom_script(&f, STORAGE_ASSERT "$('c').disabled=true;is(document.activeElement,$('c'),'a01 until the step');take();",
               "focus state: disabled");
    focus_state_step(&f, true, "focus state: the step lets a disabled field go");
    dom_script(&f, STORAGE_ASSERT "is(document.activeElement,document.body,'a01 after');"
               "is(take(),'blur c rel - act body|focusout c rel - act body','a01 the events');is(st('c'),'','a01 cleared');"
               "$('c').disabled=false;$('b').focus();$('b').setAttribute('data-hidden','');take();",
               "focus state: after the disabled step");
    focus_state_step(&f, true, "focus state: the step lets a hidden field go");
    dom_script(&f, STORAGE_ASSERT "is(take(),'blur b rel - act body|focusout b rel - act body','a02');"
               "$('b').removeAttribute('data-hidden');$('b').focus();$('b').parentNode.setAttribute('inert','');take();",
               "focus state: after the hidden step");
    focus_state_step(&f, true, "focus state: the step lets an inert field go");
    dom_script(&f, STORAGE_ASSERT "is(take(),'blur b rel - act body|focusout b rel - act body','a03');"
               "$('b').parentNode.removeAttribute('inert');",
               "focus state: after the inert step");
    /* m14 (Chrome 159): a media query that hides the focused field on a
     * resize, with no change to the document, blurs it at the next
     * rendering update. The step keys on the host's style generation as
     * well as the document's version: with neither moved it asks nothing,
     * and the style the host changed is judged once its generation moves. */
    dom_script(&f, STORAGE_ASSERT "$('c').focus();take();", "focus state: m14 the field the media query will hide");
    focus_state_step(&f, false, "focus state: m14 the step after the focus");
    unsigned primes = focus_primes, lookups = focus_lookups;
    focus_style_hides = "c";
    focus_state_step(&f, false, "focus state: m14 a step with neither the document nor the style moved runs nothing");
    check(focus_primes == primes && focus_lookups == lookups,
          "focus state: m14 a step with neither the document nor the style moved asks nothing");
    focus_style_generation_now++;
    focus_state_step(&f, true, "focus state: m14 the step after the style moved lets the hidden field go");
    dom_script(&f, STORAGE_ASSERT "is(take(),'blur c rel - act body|focusout c rel - act body','m14 the events');"
               "is(document.activeElement,document.body,'m14 after');",
               "focus state: m14 after the step");
    focus_style_hides = NULL;
    /* With no generation to key on, the step asks every time it runs. */
    os64_dom_set_style_generation(f.binding, NULL, NULL);
    dom_script(&f, STORAGE_ASSERT "$('c').focus();take();", "focus state: no generation, a field focused");
    focus_state_step(&f, false, "focus state: no generation, the first step");
    primes = focus_primes;
    focus_state_step(&f, false, "focus state: no generation, a second step");
    check(focus_primes == primes + 1, "focus state: no generation, every step asks the style");
    fixture_free(&f);
    /* Q1: the classic reading writes the same bits. */
    DomFixture c = focus_fixture(false);
    if (!fixture_ready(&c)) return;
    dom_script(&c, STORAGE_ASSERT "document.getElementById('a').focus()", "focus state: classic focus()");
    const os64_html_node_t *a = native_id(c.document->document, "a");
    const os64_html_node_t *body = a != NULL ? a->parent : NULL;
    check(a != NULL && a->state == (OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_VISIBLE | OS64_HTML_STATE_FOCUS_WITHIN) &&
          body->state == OS64_HTML_STATE_FOCUS_WITHIN, "focus state: the classic reading writes the bits");
    if (a != NULL) os64_html_hold(c.document, a);
    dom_script(&c, STORAGE_ASSERT "document.getElementById('a').remove()", "focus state: classic removal");
    check(a != NULL && os64_dom_focused(c.binding) == NULL && a->state == 0 && body->state == 0,
          "focus state: the classic reading clears them when the removed field is let go");
    if (a != NULL) os64_html_release(c.document, a);
    fixture_free(&c);
    /* A document no binding has spoken for (os64_dom_focus_bare): the
     * window's focus written as a person's, nothing written twice, and the
     * binding's first word starting from none. */
    DomFixture n = focus_fixture(true);
    if (!fixture_ready(&n)) return;
    const os64_html_node_t *na = native_id(n.document->document, "a"), *nd = native_id(n.document->document, "d"),
                           *nds = native_id(n.document->document, "ds");
    const os64_html_node_t *nbody = na != NULL ? na->parent : NULL;
    const uint8_t FVW = OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_VISIBLE | OS64_HTML_STATE_FOCUS_WITHIN;
    if (na == NULL || nd == NULL || nds == NULL) {
        check(false, "focus bare: the page's elements");
        fixture_free(&n);
        return;
    }
    os64_dom_focus_bare(n.document, na, true, true);
    check(na->state == FVW && nbody->state == OS64_HTML_STATE_FOCUS_WITHIN,
          "focus bare: a press on a field shows its ring");
    uint64_t version = os64_html_version(n.document);
    os64_dom_focus_bare(n.document, na, true, true);
    check(os64_html_version(n.document) == version, "focus bare: the same focus writes nothing");
    os64_dom_focus_bare(n.document, nd, true, true);
    check(na->state == 0 && nd->state == (OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_WITHIN) &&
          nbody->state == OS64_HTML_STATE_FOCUS_WITHIN && nds->state == 0,
          "focus bare: a press on a box moves the bits and shows no ring");
    os64_dom_focus_bare(n.document, nd, false, true);
    check(nd->state == FVW, "focus bare: a key's focus shows the ring");
    os64_dom_focus_bare(n.document, nd, false, false);
    check(nd->state == OS64_HTML_STATE_FOCUS_WITHIN && nbody->state == OS64_HTML_STATE_FOCUS_WITHIN,
          "focus bare: without the window's focus, :focus-within alone");
    os64_dom_focus_bare(n.document, NULL, false, true);
    check(nd->state == 0 && nbody->state == 0 && nbody->parent->state == 0, "focus bare: no element, no bits");
    os64_dom_focus_bare(n.document, na, false, true);
    check(os64_dom_focus_adopt(n.binding, NULL) == false && na->state == 0 && nbody->state == 0,
          "focus bare: the binding's first word clears what was written bare");
    fixture_free(&n);
}

/* FOCUS_WITHIN cleared along the chain it was set along, not the flat
 * tree as it stands at the loss: a slot removed, a slot attribute
 * changed, an ancestor given a shadow root and fallback content replaced
 * by an assigned node each cut the focused element off its flat
 * ancestors before the blur, and a blur listener removing the common
 * wrapper takes the foot out of the tree before the fixup that drops it
 * (focus.c within_move, bits_clear_all). */
static void dom_focus_within_chain_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG FOCUS_STATE
        "globalThis.none=(m,...els)=>{const all=[...els,document.body,document.documentElement];"
        "is(all.map(st).join(''),'',m)};"
        "{const h=document.createElement('div');document.body.append(h);"
        "const r=h.attachShadow({mode:'open'});r.innerHTML='<div id=w><slot></slot></div>';"
        "h.innerHTML='<input id=s1>';const w=r.getElementById('w');$('s1').focus();"
        "is(st(w)+st(h)+st(document.body),'WWW','a slot: the chain');"
        "w.remove();$('s1').blur();none('a slot removed, then the blur',w,h);h.remove();}",
        "focus within: a slot removed");
    dom_script(&f, STORAGE_ASSERT
        "{const h=document.createElement('div');document.body.append(h);"
        "const r=h.attachShadow({mode:'open'});r.innerHTML='<p id=w2><slot name=x></slot></p><slot></slot>';"
        "h.innerHTML='<input id=s2 slot=x>';const w=r.getElementById('w2');$('s2').focus();"
        "is(st(w),'W','a named slot: the chain');"
        "$('s2').setAttribute('slot','y');$('s2').blur();none('the slot attribute changed, then the blur',w,h);h.remove();}",
        "focus within: the slot attribute changed");
    dom_script(&f, STORAGE_ASSERT
        "{const a=document.createElement('div');a.innerHTML='<span id=mid><input id=s3></span>';document.body.append(a);"
        "$('s3').focus();is(st(a)+st('mid'),'WW','an ancestor: the chain');"
        "a.attachShadow({mode:'open'});$('s3').blur();none('a shadow root on an ancestor, then the blur',a,$('mid'));a.remove();}",
        "focus within: an ancestor given a shadow root");
    dom_script(&f, STORAGE_ASSERT
        "{const h=document.createElement('div');document.body.append(h);"
        "const r=h.attachShadow({mode:'open'});r.innerHTML='<div id=w4><slot><input id=fb></slot></div>';"
        "const w=r.getElementById('w4'),fb=r.getElementById('fb');fb.focus();"
        "is(st(fb)+st(w)+st(h),'FVWWFW','fallback: the chain');"
        "h.append(document.createElement('b'));fb.blur();none('a node assigned over the fallback, then the blur',w,h,fb);h.remove();}",
        "focus within: a node assigned over focused fallback content");
    /* The fixup with no focused element to let go: the blur moved the foot
     * to the common wrapper, which the blur's listener removes. */
    dom_script(&f, STORAGE_ASSERT
        "{const wrap=document.createElement('div');wrap.innerHTML='<input id=x1><input id=x2>';document.body.append(wrap);"
        "$('x1').focus();$('x1').addEventListener('blur',()=>wrap.remove(),{once:true});"
        "const x2=$('x2');x2.focus();is(document.activeElement,document.body,'the common wrapper removed in the blur');"
        "document.body.append(wrap);is(st(wrap)+st('x1')+st(x2),'','the wrapper put back holds no bit');"
        "none('and nothing above it',wrap);wrap.remove();}",
        "focus within: the common wrapper removed in the blur");
    fixture_free(&f);
}

/* FOCUS_WITHIN follows the flat tree as it stands when it changes above an
 * element that keeps the focus (Codex #939 round 1): a slot attribute
 * moved, slots renamed, a slot added before the one it was in, an
 * ancestor given a shadow root that slots it. The focus step records the
 * chain again, and the shared tail keeps its bit untouched. Chrome 159
 * keeps the chain it set at the focus for good (m12: the old wrapper still
 * matches after a blur and a focus, and after the focus has gone), which
 * is no answer a page can use; Selectors 4 and moveBefore's own WPT test
 * want the chain the flat tree has. A step after a change the chain does
 * not feel writes nothing. */
static void dom_focus_within_flat_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG FOCUS_STATE
        "{const h=document.createElement('div');h.id='fh';document.body.append(h);"
        "const r=h.attachShadow({mode:'open'});"
        "r.innerHTML='<div id=wc></div><div id=wa><slot id=sa name=a></slot></div><div id=wb><slot id=sb name=b></slot></div>';"
        "h.innerHTML='<input id=fi slot=a>';globalThis.W=id=>r.getElementById(id);"
        "globalThis.chain=()=>['wc','wa','sa','wb','sb'].map(id=>id+':'+st(W(id))).join(' ')+' host:'+st(h)+' body:'+st(document.body);"
        "$('fi').focus();is(chain(),'wc: wa:W sa:W wb: sb: host:W body:W','the chain through slot a');"
        "$('fi').slot='b';is(chain(),'wc: wa:W sa:W wb: sb: host:W body:W','a slot attribute moved: as recorded until the step');}",
        "focus within: the flat tree changes under a kept focus");
    focus_state_step(&f, false, "focus within: the step after a slot attribute moved runs no task");
    dom_script(&f, STORAGE_ASSERT
        "is(chain(),'wc: wa: sa: wb:W sb:W host:W body:W','a slot attribute moved: the step records slot b');"
        "is(document.activeElement,$('fi'),'still focused');"
        "W('sb').name='x';W('sa').name='b';",
        "focus within: after a slot attribute");
    focus_state_step(&f, false, "focus within: the step after slots renamed");
    dom_script(&f, STORAGE_ASSERT
        "is(chain(),'wc: wa:W sa:W wb: sb: host:W body:W','slots renamed: the slot now named b');"
        "{const s=document.createElement('slot');s.name='b';s.id='sc';W('wc').append(s)}",
        "focus within: after slots renamed");
    focus_state_step(&f, false, "focus within: the step after a slot added before");
    dom_script(&f, STORAGE_ASSERT
        "is(chain()+' sc:'+st(W('sc')),'wc:W wa: sa: wb: sb: host:W body:W sc:W','a slot added before: the first slot of the name');"
        "{const a=document.createElement('div');a.id='fa';a.innerHTML='<span id=fm><input id=fj></span>';document.body.append(a);"
        "$('fj').focus();a.attachShadow({mode:'open'}).innerHTML='<p id=w2><slot></slot></p>';"
        "globalThis.W2=()=>a.shadowRoot.getElementById('w2');is(st(W2()),'','a shadow root on an ancestor: as recorded')}",
        "focus within: after a slot added");
    focus_state_step(&f, false, "focus within: the step after a shadow root on an ancestor");
    dom_script(&f, STORAGE_ASSERT
        "is(st(W2())+st('fm')+st('fa')+st(document.body),'WWWW','a shadow root on an ancestor: the step records its slot');"
        "is(chain(),'wc: wa: sa: wb: sb: host: body:W','the old chain cleared, the shared tail kept');"
        "$('plain').setAttribute('data-x','1');",
        "focus within: after a shadow root on an ancestor");
    uint64_t before = os64_html_version(f.document);
    focus_state_step(&f, false, "focus within: the step after a change the chain does not feel");
    check(os64_html_version(f.document) == before, "focus within: a step with the chain unchanged writes nothing");
    fixture_free(&f);
}

/* m13 (Chrome 159): the removal fixup runs at the outermost reactions pop
 * BEFORE the reactions the call queued, so a disconnectedCallback hears
 * the removed element already blurred and a focus it makes is its own: a
 * wrapper moved or removed while its input holds the focus, the callback
 * focusing another input, the same input again, or another input it then
 * removes; and the moved input's neighbours with no callback (blur() and
 * focus() after the move or the removal), and two wrappers one call takes
 * out. An element a removal left out of the tree has its blur heard on
 * itself (hear): the fixup sends it there after the removal, where
 * Chrome's is sent before and reaches the document too (DEBTS). Then a
 * move the host made, which waits for the step. */
static void dom_focus_fixup_reaction_cases(void)
{
    DomFixture f = focus_fixture(true);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT FOCUS_LOG FOCUS_STATE
        "globalThis.onDis=null;"
        "customElements.define('x-w',class extends HTMLElement{disconnectedCallback(){"
        "log.push('dcb '+this.id);if(onDis)onDis(this)}});"
        "globalThis.box=document.createElement('div');globalThis.p3=document.createElement('div');"
        "document.body.append(box,p3);"
        "globalThis.build=()=>{onDis=null;box.innerHTML="
        "'<x-w id=w1><input id=ma></x-w><input id=mb><x-w id=w2><input id=mc></x-w>';p3.textContent='';"
        "globalThis.ma=$('ma');globalThis.mb=$('mb');globalThis.mc=$('mc');ma.focus();take()};"
        "const A='blur ma rel - act body|focusout ma rel - act body';"
        "build();onDis=()=>mb.focus();p3.append($('w1'));"
        "is(take(),A+'|dcb w1|focus mb rel - act mb|focusin mb rel - act mb','m13 a wrapper moved, its callback focuses b');"
        "is(document.activeElement,mb,'m13 b keeps the focus');is(st(mb)+'/'+st(ma)+'/'+st(p3)+'/'+st(box),'FVW///W',"
        "'m13 b holds the bits, a and its new place none');"
        "build();hear(ma);onDis=()=>mb.focus();$('w1').remove();"
        "is(take(),A+'|dcb w1|focus mb rel - act mb|focusin mb rel - act mb','m13 a wrapper removed, its callback focuses b');"
        "is(document.activeElement,mb,'m13 b keeps the focus after a removal');"
        "build();p3.append($('w1'));is(take(),A+'|dcb w1','m13 a wrapper moved');"
        "is(document.activeElement,document.body,'m13 a wrapper moved: nothing focused');"
        "build();onDis=()=>ma.focus();p3.append($('w1'));"
        "is(take(),A+'|dcb w1|focus ma rel - act ma|focusin ma rel - act ma','m13 the callback focuses a again');"
        "is(document.activeElement,ma,'m13 a focused again');is(st(p3)+st(box),'W','m13 the chain from its new place');"
        "build();hear(ma);hear(mb);onDis=w=>{if(w.id==='w1'){mb.focus();mb.remove()}};$('w1').remove();"
        "is(take(),A+'|dcb w1|focus mb rel - act mb|focusin mb rel - act mb|blur mb rel - act body|focusout mb rel - act body',"
        "'m13 the callback focuses b, then removes it');"
        "is(document.activeElement,document.body,'m13 b removed too');"
        "build();hear(ma);onDis=w=>{if(w.id==='w1')mc.focus()};box.replaceChildren();"
        "is(take(),A+'|dcb w1|dcb w2','m13 two wrappers one call takes out');"
        "is(document.activeElement,document.body,'m13 c was out of the tree');"
        "build();p3.append(ma);ma.focus();"
        "is(take(),A+'|focus ma rel - act ma|focusin ma rel - act ma','m13 the input moved, then focus() on it');"
        "is(document.activeElement,ma,'m13 focused in its new place');"
        "build();hear(ma);ma.remove();p3.append(ma);ma.focus();"
        "is(take(),A+'|focus ma rel - act ma|focusin ma rel - act ma','m13 removed, put back, focus() on it');"
        "build();p3.append(ma);ma.blur();is(take(),A,'m13 the input moved, then blur()');"
        "build();hear(ma);ma.remove();ma.blur();is(take(),A,'m13 the input removed, then blur()');"
        "box.remove();p3.remove();",
        "focus: m13, the fixup before the call's reactions");
    /* A move no script verb made (the host's) is answered at the step: a
     * focus a script made in between keeps the focus through it, the step
     * letting go only the element the move took. */
    dom_script(&f, STORAGE_ASSERT "$('b').focus();", "focus: the field the host will move");
    const os64_html_node_t *b = native_id(f.document->document, "b"), *c = native_id(f.document->document, "c");
    check(b != NULL && c != NULL && b->parent != NULL &&
              os64_html_insert(f.document, (os64_html_node_t *)b->parent, (os64_html_node_t *)b, NULL) >= 0,
          "focus: the host moves the focused field");
    dom_script(&f, STORAGE_ASSERT "$('c').focus();take();", "focus: a script focuses another after the move");
    focus_state_step(&f, true, "focus: the step answers the host's move");
    dom_script(&f, STORAGE_ASSERT "is(take(),'','the step blurs nothing');is(document.activeElement,$('c'),'c kept');"
               "is(st('c')+'/'+st('b'),'FVW/','c keeps its bits');",
               "focus: a focus made after the host's move is not let go for it");
    fixture_free(&f);
}

static void dom_focus_cases(void)
{
    dom_focus_state_cases();
    dom_focus_within_chain_cases();
    dom_focus_within_flat_cases();
    dom_focus_fixup_reaction_cases();
    dom_focus_detach_case();
    dom_focus_host_blur_case();
    dom_focus_label_origin_case();
    dom_focus_caps_case();
    dom_focus_step_cases();
    dom_focus_reentry_cases();
    dom_focus_shape_cases();
    dom_focus_person_cases();
    dom_focus_press_cases();
    dom_focus_press_reached_case();
    dom_focus_table_case();
}
