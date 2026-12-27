/* :hover and :active (pointer.c, state_chain.c; HOVER.md): the rows of
 * Chrome 159's captures (kit frames-f3/click HOVER_STATE.md § 1, reports
 * chrome-h1m2-20261225-160549, chrome-h1f2-20261225-160330 and
 * chrome-h1a-20261225-160536), then the records' own lifecycle: a removal,
 * an adoption, a flat tree changed under a record, a refused allocation,
 * and the record a host keeps for a document no binding's pointer writes. */

#define HOVER_LOG \
    "function assert(x,m){if(!x)throw Error(m||'assertion');}" \
    "globalThis.$=id=>document.getElementById(id);" \
    "globalThis.nm=e=>e.id||e.localName;" \
    "globalThis.H=(r=document)=>[...r.querySelectorAll(':hover')].map(nm).join();" \
    "globalThis.A=(r=document)=>[...r.querySelectorAll(':active')].map(nm).join();" \
    "globalThis.is=(got,want,m)=>assert(got===want,m+': '+got+' not '+want);"

static size_t hover_bits(const os64_html_document_t *doc, const os64_html_node_t *node, uint8_t bit)
{
    size_t n = node->kind == OS64_HTML_ELEMENT && (node->state & bit) != 0;
    if (node->shadow_root != NULL) n += hover_bits(doc, node->shadow_root, bit);
    for (const os64_html_node_t *c = node->first_child; c != NULL; c = c->next) n += hover_bits(doc, c, bit);
    return n;
}

static DomFixture hover_fixture(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = DOCUMENT_URL;
    options.modern = options.shadow_trees = true;
    return fixture_new(&options);
}

static void dom_hover_rows_cases(void)
{
    DomFixture f = hover_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, HOVER_LOG
        "document.body.innerHTML='<div id=outer><div id=mid><div id=leaf></div><div id=leaf2></div></div></div>'"
        "+'<label id=lab for=cb><i id=in>x</i></label><p id=cp><input type=checkbox id=cb></p>'"
        "+'<label id=wl><i id=wi>x</i><input id=wt></label><button id=dis disabled>d</button>'"
        "+'<div id=host><span id=sl></span></div>';"
        "globalThis.root=$('host').attachShadow({mode:'open'});"
        "root.innerHTML='<div id=sw><b id=sin></b><slot id=slot></slot></div>';is(H()+A(),'','at rest');",
        "hover: setup");
    pointer_send(&f, "leaf", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is(H(),'html,body,outer,mid,leaf','the element and its ancestors');is(A(),'','no press')",
               "hover: the element and every ancestor");
    pointer_send(&f, "in", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is(H(),'html,body,lab,in,cb','a label brings its control, without its ancestors')",
               "hover: a label's control");
    pointer_send(&f, "wi", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is(H(),'html,body,wl,wi,wt','a label around its control')", "hover: a wrapped control");
    pointer_send(&f, "wt", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is(H(),'html,body,wl,wt','the control itself, once')", "hover: the wrapped control under the pointer");
    pointer_send(&f, "sl", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is(H(),'html,body,host,sl','a slotted child: the host');is(H(root),'sw,slot','its slot in the tree')",
               "hover: a slotted child, its slot and the host");
    const os64_html_node_t *host = native_id(f.document->document, "host");
    os64_dom_pointer_sample_t inner = {.action = OS64_DOM_POINTER_MOVE,
        .hit = host != NULL ? native_id(host->shadow_root, "sin") : NULL,
        .event = {.button = -1}};
    os64_js_outcome_t out;
    check(inner.hit != NULL && os64_dom_pointer_dispatch(f.binding, &inner, NULL, NULL, NULL, &out) == OS64_JS_OK,
          "hover: a move inside a shadow tree");
    dom_script(&f, "is(H(),'html,body,host','inside a shadow tree: the host');is(H(root),'sw,sin','the inner chain')",
               "hover: inside a shadow tree");
    pointer_send(&f, NULL, OS64_DOM_POINTER_BOUNDARY, -1, 0);
    dom_script(&f, "is(H()+H(root),'','out of the page')", "hover: leaving clears it");

    /* What the events read. */
    dom_script(&f,
        "globalThis.log=[];for(const t of ['pointerover','pointerout','mouseover','mouseout'])$('mid').addEventListener(t,"
        "e=>log.push(t+' '+nm(e.target)+' '+e.target.matches(':hover')+' '+$('mid').matches(':hover')));"
        "for(const t of ['pointerdown','mousedown','pointerup','mouseup','click'])$('outer').addEventListener(t,"
        "e=>log.push(t+' '+A()));", "hover: listeners");
    pointer_send(&f, "leaf", OS64_DOM_POINTER_MOVE, -1, 0);
    pointer_send(&f, "lab", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f,
        "is(log.join('|'),'pointerover leaf true true|mouseover leaf true true|pointerout leaf false false|"
        "mouseout leaf false false','the state after the move, in its first event');log=[];",
        "hover: written before the move's first event");
    pointer_send(&f, "leaf", OS64_DOM_POINTER_DOWN, 0, 1);
    dom_script(&f, "is(log.filter(x=>/down/.test(x)).join('|'),'pointerdown html,body,outer,mid,leaf|"
        "mousedown html,body,outer,mid,leaf','set before pointerdown');log=[];", "active: written before pointerdown");
    pointer_send(&f, "leaf2", OS64_DOM_POINTER_MOVE, -1, 1);
    dom_script(&f, "is(A(),'html,body,outer,mid,leaf','held off it');is(H(),'html,body,outer,mid,leaf2','hover goes on')",
               "active: stays on the pressed chain while the pointer goes");
    pointer_send(&f, "leaf2", OS64_DOM_POINTER_DOWN, 2, 3);
    pointer_send(&f, "leaf2", OS64_DOM_POINTER_UP, 0, 2);
    dom_script(&f, "is(A(),'html,body,outer,mid,leaf','until the last button is up');log=[]",
               "active: a second button neither moves nor ends it");
    pointer_send(&f, "leaf", OS64_DOM_POINTER_UP, 2, 0);
    dom_script(&f, "is(log.filter(x=>/pointerup|mouseup/.test(x)).join('|'),'pointerup |mouseup ','gone before pointerup');"
        "is(A(),'','released');is(H(),'html,body,outer,mid,leaf','hover stays')", "active: cleared before pointerup");
    for (int button = 1; button < 3; button++) {
        pointer_send(&f, "leaf", OS64_DOM_POINTER_DOWN, button, button == 1 ? 4 : 2);
        dom_script(&f, "is(A(),'html,body,outer,mid,leaf','any button')", "active: the middle and the secondary set it");
        pointer_send(&f, "leaf", OS64_DOM_POINTER_UP, button, 0);
    }
    dom_script(&f, "$('leaf').onpointerdown=$('leaf').onmousedown=e=>e.preventDefault()", "active: prevented");
    pointer_send(&f, "leaf", OS64_DOM_POINTER_DOWN, 0, 1);
    dom_script(&f, "is(A(),'html,body,outer,mid,leaf','preventDefault changes nothing')", "active: preventDefault");
    pointer_send(&f, "leaf", OS64_DOM_POINTER_UP, 0, 0);
    pointer_send(&f, "dis", OS64_DOM_POINTER_DOWN, 0, 1);
    dom_script(&f, "is(A()+' '+H(),'html,body,dis html,body,dis','a disabled button matches both')", "active: a disabled button");
    pointer_send(&f, "dis", OS64_DOM_POINTER_UP, 0, 0);
    pointer_send(&f, "lab", OS64_DOM_POINTER_DOWN, 0, 1);
    dom_script(&f, "is(A(),'html,body,lab,cb','a label brings its control');"
                   "$('lab').onpointercancel=e=>{globalThis.C='seen '+A()}", "active: a label's control");
    pointer_send(&f, "lab", OS64_DOM_POINTER_CANCEL, 0, 0);
    dom_script(&f, "is(C,'seen ','gone before pointercancel');is(A()+H(),'','a cancel ends both');"
                   "$('lab').onpointercancel=null", "active: a cancel");

    /* Capture: hover follows the pointer events' target. */
    dom_script(&f, "$('leaf').onpointerdown=e=>$('leaf').setPointerCapture(1)", "hover: capture set");
    pointer_send(&f, "leaf", OS64_DOM_POINTER_MOVE, -1, 0);     /* ends the cancel's drain */
    pointer_send(&f, "leaf", OS64_DOM_POINTER_DOWN, 0, 1);
    pointer_send(&f, "lab", OS64_DOM_POINTER_MOVE, -1, 1);
    dom_script(&f, "is(H(),'html,body,outer,mid,leaf','held by the capture');"
                   "for(const n of ['pointerup','mouseup','lostpointercapture','click'])$('leaf')['on'+n]=e=>(window.K=window.K||[]).push(n+' '+H())",
               "hover: stays on the capture target");
    pointer_send(&f, "lab", OS64_DOM_POINTER_UP, 0, 0);
    dom_script(&f, "is(H(),'html,body,lab,cb','given back at the release');"
                   "is(K.join(';'),'pointerup html,body,outer,mid,leaf;mouseup html,body,outer,mid,leaf;"
                   "lostpointercapture html,body,lab,cb;click html,body,lab,cb','after the mouseup');"
                   "for(const n of ['pointerdown','pointerup','mouseup','lostpointercapture','click'])$('leaf')['on'+n]=null",
               "hover: moves at the capture's release");
    fixture_free(&f);
}

/* What a move costs: the bits that move and no others, and nothing on one
 * element or in a tree whose state bits alone have moved. */
static void dom_hover_cost_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, "document.body.innerHTML='<div id=w><p id=a><i id=ai></i></p><p id=b></p></div>'", "hover cost: setup");
    pointer_send(&f, "ai", OS64_DOM_POINTER_MOVE, -1, 0);
    uint64_t version = os64_html_version(f.document), beyond = os64_html_version_beyond_state(f.document);
    pointer_send(&f, "ai", OS64_DOM_POINTER_MOVE, -1, 0);
    check(os64_html_version(f.document) == version, "hover cost: a move on one element writes nothing");
    pointer_send(&f, "b", OS64_DOM_POINTER_MOVE, -1, 0);
    check(os64_html_version(f.document) == version + 3, "hover cost: only the bits that moved, the shared tail untouched");
    size_t before = dom_attempts;
    pointer_send(&f, "ai", OS64_DOM_POINTER_MOVE, -1, 0);
    pointer_send(&f, "b", OS64_DOM_POINTER_MOVE, -1, 0);
    check(dom_attempts == before, "hover cost: an unheard move allocates nothing");
    check(os64_html_version_beyond_state(f.document) == beyond, "hover cost: the document has not moved beyond its state");
    fixture_free(&f);
}

/* The tree changed under a record. */
static void dom_hover_tree_cases(void)
{
    DomFixture f = hover_fixture();
    if (!fixture_ready(&f)) return;
    dom_script(&f, HOVER_LOG
        "globalThis.fill=()=>{document.body.innerHTML='<div id=w><p id=a><i id=ai></i></p><p id=b></p></div>'"
        "+'<label id=lab for=cb></label><input type=checkbox id=cb>'};fill();"
        "globalThis.st=e=>(e.matches(':hover')?'H':'')+(e.matches(':active')?'A':'');", "hover tree: setup");
    pointer_send(&f, "ai", OS64_DOM_POINTER_DOWN, 0, 1);
    dom_script(&f, "var ai=$('ai');ai.remove();is(st(ai),'','the removed one lets both go');"
        "is(H()+' '+A(),'html,body,w,a html,body,w,a','the parent has them at once')", "hover tree: the hovered element removed");
    dom_script(&f, "$('a').append(ai);is(st(ai),'','put back, it holds none');var a=$('a');a.remove();"
        "is(st(a)+st(ai),'','an ancestor removed');is(H()+' '+A(),'html,body,w html,body,w','the ancestor left')",
        "hover tree: an ancestor removed");
    pointer_send(&f, "w", OS64_DOM_POINTER_UP, 0, 0);
    dom_script(&f, "fill()", "hover tree: again");
    pointer_send(&f, "lab", OS64_DOM_POINTER_DOWN, 0, 1);
    dom_script(&f, "var cb=$('cb');is(st(cb),'HA','a label over its control');cb.remove();is(st(cb),'','the control removed');"
        "is(H()+' '+A(),'html,body,lab html,body,lab','the label keeps them')", "hover tree: a label's control removed");
    pointer_send(&f, "lab", OS64_DOM_POINTER_UP, 0, 0);
    /* Another document of the group takes the pressed chain's middle. */
    dom_script(&f, "fill();globalThis.other=document.implementation.createHTMLDocument('o')", "hover tree: another document");
    pointer_send(&f, "ai", OS64_DOM_POINTER_DOWN, 0, 1);
    dom_script(&f, "var a=$('a');other.body.append(a);is(st(a)+st(a.firstChild),'','adopted, it holds none');"
        "is(H()+' '+A(),'html,body,w html,body,w','left behind: the ancestor');is(H(other)+A(other),'','none in the other')",
        "hover tree: a pressed element adopted by another document");
    pointer_send(&f, "w", OS64_DOM_POINTER_UP, 0, 0);
    /* The flat tree changed with no removal of the hovered element. */
    dom_script(&f, "document.body.innerHTML='<div id=h><u id=s slot=x></u></div>';var h=$('h');"
        "globalThis.r=h.attachShadow({mode:'open'});r.innerHTML='<p id=p1><slot name=x></slot></p><p id=p2><slot name=y></slot></p>'",
        "hover tree: slots");
    pointer_send(&f, "s", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is(H(r),'p1,slot','through slot x');$('s').slot='y'", "hover tree: a slot attribute moved");
    pointer_send(&f, "s", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is(H(r),'p2,slot','a move on the same element follows the flat tree');"
        "is(r.querySelector('#p1').matches(':hover'),false,'the old wrapper let go')", "hover tree: the record follows a re-slot");
    /* A listener takes the common ancestor out in the move's own mouseout. */
    dom_script(&f, "fill();$('ai').addEventListener('mouseout',()=>$('w').remove(),{once:true})", "hover tree: in mouseout");
    pointer_send(&f, "ai", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "globalThis.w=$('w')", "hover tree: the ancestor kept");
    pointer_send(&f, "b", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is([...w.querySelectorAll('*'),w].map(st).join(''),'','nothing left on what was taken out');"
        "is(H(),'html,body','the ancestor left')", "hover tree: the common ancestor removed in mouseout");
    /* A press whose target its own boundary listener takes out. */
    dom_script(&f, "fill();$('ai').addEventListener('pointerover',()=>$('ai').remove(),{once:true});var ai=$('ai')",
               "hover tree: in pointerover");
    pointer_send(&f, "ai", OS64_DOM_POINTER_DOWN, 0, 1);
    dom_script(&f, "is(st(ai),'','the removed target');is(A(),'html,body,w,a','the press stands at what is left')",
               "hover tree: a press's target removed by its boundary");
    pointer_send(&f, NULL, OS64_DOM_POINTER_CANCEL, 0, 0);
    check(hover_bits(f.document, f.document->document, OS64_HTML_STATE_HOVER | OS64_HTML_STATE_ACTIVE) == 0,
          "hover tree: a cancel leaves no bit");
    /* One its own boundary listener puts elsewhere in the page. */
    dom_script(&f, "fill();$('ai').addEventListener('pointerover',()=>$('b').append($('ai')),{once:true})",
               "hover tree: moved in pointerover");
    pointer_send(&f, "w", OS64_DOM_POINTER_MOVE, -1, 0);        /* ends the cancel's drain */
    pointer_send(&f, "ai", OS64_DOM_POINTER_MOVE, -1, 0);
    dom_script(&f, "is(H(),'html,body,w,b,ai','it matches where it is now')", "hover tree: the target put elsewhere");
    /* The focus's chain is its flat-tree ancestors and no control of a label's. */
    dom_script(&f, "$('lab').tabIndex=0;$('lab').focus();is($('lab').matches(':focus-within'),true,'the label');"
        "is($('cb').matches(':focus-within'),false,'not its control')", "hover tree: a focused label brings no control");
    /* The host takes the pressed element out itself, outside any script's
     * call: the next sample finds the records behind the tree. */
    dom_script(&f, "fill();var ai=$('ai')", "hover tree: for the host's removal");
    pointer_send(&f, "ai", OS64_DOM_POINTER_DOWN, 0, 1);
    check(os64_html_remove(f.document, (os64_html_node_t *)native_id(f.document->document, "ai")) >= 0,
          "hover tree: the host removes the pressed element");
    pointer_send(&f, "b", OS64_DOM_POINTER_MOVE, -1, 1);
    dom_script(&f, "is(st(ai),'','what the host took out');is(H()+' '+A(),'html,body,w,b html,body,w,a','the held press at what is left')",
               "hover tree: a removal by the host");
    pointer_send(&f, "b", OS64_DOM_POINTER_UP, 0, 0);
    /* The binding ends with both records standing, and the document stays. */
    pointer_send(&f, "b", OS64_DOM_POINTER_DOWN, 0, 1);
    os64_dom_drain(f.binding);
    check(hover_bits(f.document, f.document->document, OS64_HTML_STATE_HOVER) == 0,
          "hover tree: a binding that ends leaves no :hover");
    check(hover_bits(f.document, f.document->document, OS64_HTML_STATE_ACTIVE) == 0,
          "hover tree: a binding that ends leaves no :active");
    fixture_free(&f);
}

/* A press in a frame, as its parent's document has it (the parent hears no
 * event). */
static void dom_hover_frame_press_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, HOVER_LOG "document.body.innerHTML='<div id=w><iframe id=fr></iframe></div><p id=p></p>';globalThis.n=0;"
        "for(const t of ['pointerdown','mousedown','pointerup','mouseup','click'])document.addEventListener(t,()=>n++)",
        "hover frame: setup");
    const os64_html_node_t *frame = native_id(f.document->document, "fr"), *text = f.document->document;
    pointer_send(&f, "fr", OS64_DOM_POINTER_BOUNDARY, -1, 0);
    os64_dom_pointer_frame_press(f.binding, frame, true);
    dom_script(&f, "is(H()+' '+A(),'html,body,w,fr html,body,w,fr','the iframe element and its ancestors')", "hover frame: pressed");
    pointer_send(&f, "p", OS64_DOM_POINTER_BOUNDARY, -1, 0);
    dom_script(&f, "is(A(),'html,body,w,fr','a boundary while it is held changes nothing')", "hover frame: a boundary");
    os64_dom_pointer_frame_press(f.binding, frame, false);
    dom_script(&f, "is(A(),'','released');is(n,0,'no event')", "hover frame: released");
    os64_dom_pointer_frame_press(f.binding, frame, true);
    dom_script(&f, "globalThis.fr=$('fr');fr.remove();is(fr.matches(':active'),false,'the frame removed');"
        "is(A(),'html,body,w','what is left')", "hover frame: the frame removed while pressed");
    os64_dom_pointer_frame_press(f.binding, NULL, false);
    dom_script(&f, "is(A(),'','released with no frame')", "hover frame: a release after the frame went");
    os64_dom_pointer_frame_press(f.binding, text, false);
    os64_dom_pointer_frame_press(NULL, NULL, true);
    fixture_free(&f);
}

/* Each allocation a press makes, refused in turn: no bit stands that the
 * record does not name, so what ends the gesture and the hover leaves none. */
static void dom_hover_refusal_cases(void)
{
    static const char *deep =
        "let at=document.body;at.innerHTML='';for(let i=0;i<40;i++){const d=document.createElement('div');d.id='d'+i;"
        "at.append(d);at=d}";
    bool refused = false;
    for (size_t cut = 1;; cut++) {
        DomFixture f = fixture_new(NULL);
        if (!fixture_ready(&f)) break;
        dom_script(&f, deep, "hover refusal: setup");
        os64_dom_pointer_sample_t sample = {.action = OS64_DOM_POINTER_MOVE,
            .hit = native_id(f.document->document, "d39"), .event = {.button = -1}};
        os64_js_outcome_t out;
        cut_arm(&binding_cut, dom_attempts + cut);
        (void)os64_dom_pointer_dispatch(f.binding, &sample, NULL, NULL, NULL, &out);
        bool reached = cut_end(&binding_cut);
        size_t hover = hover_bits(f.document, f.document->document, OS64_HTML_STATE_HOVER);
        check(hover == 0 || hover == 42, "hover refusal: the whole chain or none of it");
        refused = refused || hover == 0;
        pointer_send(&f, NULL, OS64_DOM_POINTER_BOUNDARY, -1, 0);
        check(hover_bits(f.document, f.document->document, OS64_HTML_STATE_HOVER) == 0,
              "hover refusal: leaving clears what stands");
        pointer_send(&f, "d39", OS64_DOM_POINTER_MOVE, -1, 0);
        check(hover_bits(f.document, f.document->document, OS64_HTML_STATE_HOVER) == 42,
              "hover refusal: the next move writes the chain");
        fixture_free(&f);
        if (!reached) break;
    }
    check(refused, "hover refusal: a cut reached the record");
}

/* A document whose pointer no binding is told. */
static void dom_hover_bare_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, HOVER_LOG "document.body.innerHTML='<label id=lab for=cb></label><p id=p><input id=cb></p><p id=q></p>'",
               "hover bare: setup");
    const os64_html_node_t *root = f.document->document;
    os64_dom_pointer_bare_t *bare = os64_dom_pointer_bare_new(f.document);
    check(bare != NULL, "hover bare: a record");
    os64_dom_pointer_bare_hover(bare, native_id((os64_html_node_t *)root, "lab"));
    os64_dom_pointer_bare_press(bare, native_id((os64_html_node_t *)root, "lab"));
    dom_script(&f, "is(H()+' '+A(),'html,body,lab,cb html,body,lab,cb','a label and its control')", "hover bare: written");
    uint64_t version = os64_html_version(f.document);
    os64_dom_pointer_bare_hover(bare, native_id((os64_html_node_t *)root, "lab"));
    check(os64_html_version(f.document) == version, "hover bare: the same node writes nothing");
    os64_dom_pointer_bare_hover(bare, native_id((os64_html_node_t *)root, "q"));
    dom_script(&f, "is(H()+' '+A(),'html,body,q html,body,lab,cb','each its own')", "hover bare: hover moved");
    /* The birth of a binding's own pointer, mid-press: the bare record goes
     * and the binding's starts from none. */
    os64_dom_pointer_bare_free(bare);
    check(hover_bits(f.document, root, OS64_HTML_STATE_HOVER | OS64_HTML_STATE_ACTIVE) == 0,
          "hover bare: freed, it leaves no bit");
    pointer_send(&f, "q", OS64_DOM_POINTER_MOVE, -1, 1);
    dom_script(&f, "is(H()+' '+A(),'html,body,q ','the press began before the binding: hover alone')",
               "hover bare: the binding's own record from then on");
    os64_dom_pointer_bare_hover(NULL, root);
    os64_dom_pointer_bare_press(NULL, root);
    os64_dom_pointer_bare_free(NULL);
    fixture_free(&f);
}

static void dom_hover_cases(void)
{
    dom_hover_rows_cases();
    dom_hover_cost_cases();
    dom_hover_tree_cases();
    dom_hover_frame_press_cases();
    dom_hover_refusal_cases();
    dom_hover_bare_cases();
}
#undef HOVER_LOG
