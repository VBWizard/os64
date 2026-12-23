/* checkVisibility (MEMBERS.md slice 4a; the design state's § 3.3), over a
 * fake text-style provider that reads an element's `data-v`: n is
 * `display: none` and c `display: contents`, both for itself; h is
 * `visibility: hidden` and s `visible` again, inherited as CSS does; o is
 * `opacity: 0`, its own. An ancestor's n makes the element unrendered, as
 * a host's does. */

typedef struct {
    size_t calls, firsts;
    bool refuse;
} VisibilityFake;

static bool visibility_fake(void *opaque, const os64_html_node_t *element, os64_dom_text_style_t *out)
{
    VisibilityFake *f = opaque;
    f->calls++;
    if (f->refuse) return false;
    if (element == NULL) {
        f->firsts++;
        return true;
    }
    memset(out, 0, sizeof(*out));
    out->rendered = true;
    out->visible = true;
    bool decided = false;
    for (const os64_html_node_t *n = element; n != NULL && n->kind == OS64_HTML_ELEMENT; n = n->parent) {
        const os64_html_attr_t *v = os64_html_attr(n, "data-v");
        char k = v != NULL ? v->value[0] : 0;
        if (k == 'n') out->rendered = false;
        if (!decided && (k == 'h' || k == 's')) {
            out->visible = k == 's';
            decided = true;
        }
        if (n == element) {
            out->display = k == 'c' ? OS64_DOM_TEXT_CONTENTS : OS64_DOM_TEXT_BLOCK;
            out->transparent = k == 'o';
        }
    }
    return true;
}

#define VIS_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}"

static void members_visibility_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, VIS_ASSERT
        "var d=Object.getOwnPropertyDescriptor(Element.prototype,'checkVisibility');"
        "assert(d&&typeof d.value==='function'&&d.writable&&d.configurable,'a method on Element');"
        "assert(d.value.length===0&&d.value.name==='checkVisibility','its length and name');"
        "var p=document.createElement('p');document.body.append(p);globalThis.p=p;"
        "assert(p.checkVisibility()===false,'no provider: false');"
        "var t=false;try{d.value.call(new Text('x'))}catch(e){t=e.name==='TypeError'}assert(t,'a Text has none');",
        "members: checkVisibility without a provider");
    VisibilityFake fake = {0};
    os64_dom_set_text_style(f.binding, visibility_fake, &fake);
    dom_script(&f, VIS_ASSERT
        "function el(v,parent){var e=document.createElement('div');if(v)e.dataset.v=v;(parent||document.body).append(e);return e}"
        "var O={checkOpacity:true},V={checkVisibilityCSS:true},A={opacityProperty:true,visibilityProperty:true};"
        "function all(e,want,m){for(var o of [undefined,null,{},O,V,A,{contentVisibilityAuto:true}])"
        "assert(e.checkVisibility(o)===want,m+' with '+JSON.stringify(o))}"
        "all(el(),true,'plain');all(document.documentElement,true,'html');"
        "all(el('n'),false,'display none');all(el(null,el('n')),false,'inside display none');"
        "var c=el('c');all(c,false,'display contents itself');all(el(null,c),true,'a display contents child');"
        "all(document.createElement('div'),false,'detached');"
        "var h=el('h');assert(h.checkVisibility()&&h.checkVisibility(O)&&!h.checkVisibility(V)&&!h.checkVisibility({visibilityProperty:true}),'hidden: the visibility option alone');"
        "var hc=el(null,h);assert(hc.checkVisibility()&&!hc.checkVisibility(V),'hidden inherited');"
        "assert(el('s',h).checkVisibility(V),'visible again under hidden');"
        "var o=el('o');assert(o.checkVisibility()&&o.checkVisibility(V)&&!o.checkVisibility(O)&&!o.checkVisibility({opacityProperty:true}),'opacity 0: the opacity option alone');"
        "var oc=el(null,el(null,o));assert(oc.checkVisibility()&&!oc.checkVisibility(O),'an ancestor at opacity 0');"
        /* A shadow tree's element goes on to its host, and a slotted child
         * through its slot. */
        "var host=el('o');var root=host.attachShadow({mode:'open'});root.innerHTML='<span id=in></span><slot></slot>';"
        "var inner=root.getElementById('in');assert(inner.checkVisibility()&&!inner.checkVisibility(O),'the host at opacity 0');"
        "var slotted=el(null,host);assert(!slotted.checkVisibility(O),'a slotted child through its host');"
        /* The dictionary's members are read in order, each once, and a
         * non-object throws. */
        "var read=[];var proxy=new Proxy({},{get(t,k){read.push(String(k));return undefined}});"
        "el().checkVisibility(proxy);"
        "assert(read.join()==='checkOpacity,checkVisibilityCSS,contentVisibilityAuto,opacityProperty,visibilityProperty','read order: '+read.join());"
        "for(var bad of [true,1,'x']){var threw=false;try{el().checkVisibility(bad)}catch(e){threw=e.name==='TypeError'}assert(threw,'not a dictionary: '+bad)}",
        "members: checkVisibility's rows");
    // One call to make the style current per read, then one an element:
    // the opacity option walks the ancestors.
    fake.calls = fake.firsts = 0;
    dom_script(&f, "p.checkVisibility()", "members: checkVisibility's cost");
    check(fake.firsts == 1 && fake.calls == 2, "members: checkVisibility, one first call and one for the element");
    fake.calls = fake.firsts = 0;
    dom_script(&f, "p.checkVisibility({checkOpacity:true})", "members: checkVisibility's cost with opacity");
    check(fake.firsts == 1 && fake.calls == 5, "members: and with opacity, each of p, body and html once more");
    fake.refuse = true;
    dom_script(&f, VIS_ASSERT "assert(p.checkVisibility()===false,'a refused style')", "members: checkVisibility refused");
    fixture_free(&f);
}
