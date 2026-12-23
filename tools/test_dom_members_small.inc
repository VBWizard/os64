/* SLICE 4A'S SMALL MEMBERS (slice 4a's design state § 1, Chrome 159's
 * answers in its third column): img.x and .y from the geometry provider,
 * currentCSSZoom, customElementRegistry on Element, Document and
 * ShadowRoot, webkitMatchesSelector, getElementsByTagNameNS on Element and
 * Document, and Node's three namespace lookups, an Attr's among them. */

typedef struct { unsigned calls; } SmallGeometry;

static bool small_geometry(void *opaque, const os64_html_node_t *node, os64_dom_geometry_t *out)
{
    ((SmallGeometry *)opaque)->calls++;
    *out = (os64_dom_geometry_t){.need = out->need};
    const os64_html_attr_t *id = os64_html_attr(node, "id");
    if (id != NULL && strcmp(id->value, "pic") == 0) {
        // Chrome's: left 33, top 44, a 2px border; x and y are the border
        // box's corner, so they are not the client rectangle's.
        out->boxed = true;
        out->x = 35.5;
        out->y = 46.5;
        out->layout_x = 33;
        out->layout_y = 44;
    } else if (id != NULL && strcmp(id->value, "gone") == 0) {
        out->layout_x = 7;
        out->layout_y = 8;
    }
    return true;
}

static void members_small_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "var own=(o,k)=>Object.getOwnPropertyDescriptor(o,k);"
        "for(const k of ['x','y']){var d=own(HTMLImageElement.prototype,k);assert(d&&d.get&&!d.set,k);}"
        "var i=new Image();assert(i.x===0&&i.y===0,'no geometry provider: 0');",
        "members: img x and y, no provider");
    SmallGeometry g = {0};
    os64_dom_set_geometry(f.binding, small_geometry, &g);
    dom_script(&f, "var p=document.createElement('img');p.id='pic';document.body.append(p);"
        "var q=document.createElement('img');q.id='gone';document.body.append(q);",
        "members: img x and y, the images");
    g.calls = 0;
    dom_script(&f, MEMBERS_ASSERT
        "assert(p.x===33&&p.y===44,'the border box corner');"
        "assert(q.x===0&&q.y===0,'no box: 0');",
        "members: img x and y");
    check(g.calls == 4, "members: one geometry read an img x or y");
    if (g.calls != 4) printf("members: %u geometry reads for four\n", g.calls);
    os64_dom_set_geometry(f.binding, NULL, NULL);
    dom_script(&f, MEMBERS_ASSERT
        "var d=Object.getOwnPropertyDescriptor(Element.prototype,'currentCSSZoom');assert(d&&d.get&&!d.set);"
        "assert(document.body.currentCSSZoom===1&&document.createElementNS('http://www.w3.org/2000/svg','svg').currentCSSZoom===1);"
        /* customElementRegistry */
        "for(const o of [Element.prototype,Document.prototype,ShadowRoot.prototype]){var r=own(o,'customElementRegistry');"
        "assert(r&&r.get&&!r.set,'an accessor');}"
        "assert(document.body.customElementRegistry===customElements&&document.customElementRegistry===customElements);"
        "var host=document.createElement('div');var root=host.attachShadow({mode:'closed'});"
        "assert(root.customElementRegistry===customElements,'a shadow root');"
        "var sget=own(ShadowRoot.prototype,'customElementRegistry').get;"
        "throws('TypeError',()=>sget.call(document.createDocumentFragment()));throws('TypeError',()=>sget.call(host));"
        "var svg=document.createElementNS('http://www.w3.org/2000/svg','svg');assert(svg.customElementRegistry===customElements);"
        "var other=document.implementation.createHTMLDocument('');"
        "assert(other.customElementRegistry===null&&other.body.customElementRegistry===null,'no window: null');"
        /* webkitMatchesSelector */
        "var w=own(Element.prototype,'webkitMatchesSelector').value;"
        "assert(typeof w==='function'&&w!==Element.prototype.matches&&w.length===1&&w.name==='webkitMatchesSelector');"
        "assert(document.body.webkitMatchesSelector('body')&&!document.body.webkitMatchesSelector('div'));"
        "throws('SyntaxError',()=>document.body.webkitMatchesSelector('['));"
        "throws('TypeError',()=>document.body.webkitMatchesSelector());",
        "members: currentCSSZoom, customElementRegistry, webkitMatchesSelector");
    dom_script(&f, MEMBERS_ASSERT
        "var HTML='http://www.w3.org/1999/xhtml',SVG='http://www.w3.org/2000/svg';"
        "var t=document.createElement('section');document.body.append(t);"
        "t.innerHTML='<div></div><div><svg><g></g></svg></div>';"
        "var none=document.createElementNS(null,'div');t.append(none);"
        "var gt=Element.prototype.getElementsByTagNameNS;"
        "assert(gt.length===2&&Document.prototype.getElementsByTagNameNS.length===2);"
        "var divs=t.getElementsByTagNameNS(HTML,'div');assert(divs.length===2,'the html divs: '+divs.length);"
        "assert(divs instanceof HTMLCollection);"
        "assert(t.getElementsByTagNameNS(HTML,'DIV').length===0,'the local name exactly');"
        "assert(t.getElementsByTagNameNS(null,'div').length===1&&t.getElementsByTagNameNS('','div').length===1,'no namespace');"
        "assert(t.getElementsByTagNameNS('*','div').length===3,'any namespace');"
        "assert(t.getElementsByTagNameNS(SVG,'*').length===2,'any name');"
        "assert(t.getElementsByTagNameNS('*','*').length===t.getElementsByTagName('*').length);"
        "t.append(document.createElement('div'));assert(divs.length===3,'live');"
        "assert(document.getElementsByTagNameNS(SVG,'g').length===1,'on a document');"
        "throws('TypeError',()=>t.getElementsByTagNameNS(HTML));",
        "members: getElementsByTagNameNS");
    dom_script(&f, MEMBERS_ASSERT
        "var HTML='http://www.w3.org/1999/xhtml',SVG='http://www.w3.org/2000/svg',MATH='http://www.w3.org/1998/Math/MathML';"
        "var XML='http://www.w3.org/XML/1998/namespace',XMLNS='http://www.w3.org/2000/xmlns/';"
        "for(const k of ['isDefaultNamespace','lookupNamespaceURI','lookupPrefix']){var m=Node.prototype[k];"
        "assert(typeof m==='function'&&m.length===1,k);throws('TypeError',()=>document.body[k]());}"
        "var b=document.body;"
        "assert(b.lookupNamespaceURI(null)===HTML&&b.lookupNamespaceURI('')===HTML&&b.lookupNamespaceURI(undefined)===HTML);"
        "assert(b.lookupNamespaceURI('xml')===XML&&b.lookupNamespaceURI('xmlns')===XMLNS&&b.lookupNamespaceURI('p')===null);"
        "assert(b.isDefaultNamespace(HTML)&&!b.isDefaultNamespace('')&&!b.isDefaultNamespace(null));"
        "assert(b.lookupPrefix(HTML)===null&&b.lookupPrefix(null)===null);"
        "assert(document.lookupNamespaceURI(null)===HTML&&document.isDefaultNamespace(HTML),'a document through its element');"
        "var h=document.createElement('div');h.innerHTML='<svg></svg><math></math>';"
        "assert(h.firstChild.lookupNamespaceURI(null)===SVG&&h.lastChild.lookupNamespaceURI(null)===MATH);"
        "var x=document.createElementNS('urn:p','p:x');"
        "assert(x.lookupNamespaceURI('p')==='urn:p'&&x.lookupNamespaceURI(null)===null&&x.lookupPrefix('urn:p')==='p');"
        "assert(x.isDefaultNamespace(null)&&!x.isDefaultNamespace('urn:p'));"
        "x.setAttributeNS(XMLNS,'xmlns:q','urn:q');assert(x.lookupNamespaceURI('q')==='urn:q'&&x.lookupPrefix('urn:q')==='q');"
        "x.setAttributeNS(XMLNS,'xmlns','urn:d');assert(x.lookupNamespaceURI(null)==='urn:d','its own declared default');"
        "var y=document.createElementNS(null,'y');y.setAttributeNS(XMLNS,'xmlns','urn:d');x.append(y);"
        "assert(y.lookupNamespaceURI(null)==='urn:d'&&y.lookupNamespaceURI('q')==='urn:q','up the parents');"
        "y.setAttributeNS(XMLNS,'xmlns','');assert(y.lookupNamespaceURI(null)===null,'an empty declaration is null');"
        "b.setAttribute('class','c');var a=b.getAttributeNode('class');"
        "assert(a.lookupNamespaceURI(null)===HTML&&a.isDefaultNamespace(HTML),'an Attr through its element');"
        "assert(Object.getOwnPropertyDescriptor(Attr.prototype,'lookupPrefix'),'an Attr answers itself');"
        "var lone=document.createAttribute('z');assert(lone.lookupNamespaceURI('xml')===null,'a detached Attr: null');"
        "assert(document.createTextNode('t').lookupNamespaceURI('xml')===null,'detached text');"
        "assert(document.createDocumentFragment().lookupNamespaceURI(null)===null&&"
        "document.implementation.createDocumentType('t','','').lookupNamespaceURI(null)===null);"
        "var c=document.createComment('c');b.append(c);assert(c.lookupNamespaceURI(null)===HTML,'a comment through its parent');"
        "c.remove();",
        "members: the namespace lookups");
    fixture_free(&f);
}
