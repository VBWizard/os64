// getBBox, getComputedTextLength, createSVGRect and SVGRect against a fake
// measure provider: an element's box is its data-box attribute ("x y w
// h"), its length data-length; data-box="refuse" answers the reason in
// data-why. What a real layout answers is the scripted host's
// (test_yonder_svg_measure.inc) and the SVG host's (test_yonder_svg_text_measure.inc).
static os64_geometry_status_t dom_measure_provider(void *opaque, const os64_html_node_t *node,
    const os64_geometry_memory_t *memory, bool (*cancelled)(void *), void *cancel_context,
    os64_dom_svg_box_t *box, os64_dom_geometry_stats_t *cost)
{
    (void)memory;(void)cancelled;(void)cancel_context;
    int *calls = opaque;
    if (calls) ++*calls;
    *cost = (os64_dom_geometry_stats_t){.layouts = 1};
    const os64_html_attr_t *a = os64_html_attr(node, "data-box");
    if (a && a->value && strcmp(a->value, "refuse") == 0) {
        const os64_html_attr_t *why = os64_html_attr(node, "data-why");
        return why && why->value && strcmp(why->value, "limit") == 0 ? OS64_GEOMETRY_LIMIT
                                                                    : OS64_GEOMETRY_ENGINE_ERROR;
    }
    *box = (os64_dom_svg_box_t){0, 0, 0, 0, 0};
    if (a && a->value) sscanf(a->value, "%lf %lf %lf %lf", &box->x, &box->y, &box->width, &box->height);
    const os64_html_attr_t *length = os64_html_attr(node, "data-length");
    if (length && length->value) sscanf(length->value, "%lf", &box->length);
    return OS64_GEOMETRY_OK;
}
static void dom_svg_measure_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, STORAGE_ASSERT
        "var NS='http://www.w3.org/2000/svg';var r=document.createElementNS(NS,'rect');"
        "throws('InvalidStateError',()=>r.getBBox());",
        "getBBox with no provider throws InvalidStateError");
    int calls = 0;
    os64_dom_set_svg_measure(f.binding, dom_measure_provider, &calls);
    dom_script(&f, STORAGE_ASSERT
        "var NS='http://www.w3.org/2000/svg';"
        "var r=document.createElementNS(NS,'rect');r.setAttribute('data-box','10 20 50 30');"
        "var b=r.getBBox();assert(b instanceof SVGRect&&String(b)==='[object SVGRect]','an SVGRect');"
        "assert(b.x===10&&b.y===20&&b.width===50&&b.height===30,'the provider\\'s box');"
        "var q=document.createElementNS(NS,'rect');q.setAttribute('data-box','0.1 102.7 1 1');var c=q.getBBox();"
        "assert(c.x===Math.fround(0.1)&&c.y===Math.fround(102.7),'the provider\\'s box is held as floats');"
        "assert(b!==r.getBBox(),'a fresh one each read');"
        "b.x=99;assert(r.getBBox().x===10,'a write does not reach the element');"
        "assert(JSON.stringify(b)==='{}','no toJSON');"
        "b.width=-3;assert(b.width===-3,'a negative width is kept');"
        "b.y=0.1;assert(b.y===Math.fround(0.1),'a float, as WebIDL\\'s');"
        "throws('TypeError',()=>{b.x=NaN});throws('TypeError',()=>{b.height=Infinity});"
        "throws('TypeError',()=>{b.width=1e300});throws('TypeError',()=>{b.width=-3.4028236e38});"
        "b.width=3.4028235e38;assert(b.width===Math.fround(3.4028235e38),'the largest float is taken');"
        "try{b.x=NaN}catch(e){assert(e.message===\"Failed to set the 'x' property on 'SVGRect': The provided float value is non-finite.\",e.message)}"
        "b.x='7';assert(b.x===7,'ToNumber');"
        "['x','y','width','height'].forEach(function(n){var d=Object.getOwnPropertyDescriptor(SVGRect.prototype,n);"
        "  assert(d&&typeof d.get==='function'&&typeof d.set==='function'&&d.enumerable&&d.configurable,n);"
        "  throws('TypeError',()=>d.get.call({}));});"
        "throws('TypeError',()=>new SVGRect());"
        "var g=document.createElementNS(NS,'g');assert(g.getBBox().width===0,'a box of zeros');"
        "assert(typeof SVGGraphicsElement.prototype.getBBox==='function'&&SVGGraphicsElement.prototype.getBBox.length===0);"
        "assert(!('getBBox' in document.body)&&!('getBBox' in document.createElementNS(NS,'linearGradient')),'graphics elements alone');"
        "throws('TypeError',()=>SVGGraphicsElement.prototype.getBBox.call(document.body));"
        "throws('TypeError',()=>SVGGraphicsElement.prototype.getBBox.call(document.createElementNS(NS,'stop')));"
        "var s=document.createElementNS(NS,'svg');var z=s.createSVGRect();"
        "assert(z instanceof SVGRect&&z.x===0&&z.y===0&&z.width===0&&z.height===0,'createSVGRect');"
        "assert(SVGSVGElement.prototype.createSVGRect.length===0&&!('createSVGRect' in g));"
        "throws('TypeError',()=>SVGSVGElement.prototype.createSVGRect.call(g));"
        "r.setAttribute('data-box','refuse');throws('InvalidStateError',()=>r.getBBox());"
        "r.setAttribute('data-why','limit');throws('QuotaExceededError',()=>r.getBBox());",
        "getBBox, SVGRect and createSVGRect: brands, members, floats and refusals");
    check(calls >= 4, "svg measure: each getBBox asks the provider");
    calls = 0;
    dom_script(&f, STORAGE_ASSERT
        "var NS='http://www.w3.org/2000/svg',P=SVGTextContentElement.prototype;"
        "var t=document.createElementNS(NS,'text');t.setAttribute('data-length','45.125');"
        "assert(t.getComputedTextLength()===45.125,'the provider\\'s length');"
        "t.setAttribute('data-length','0.1');assert(t.getComputedTextLength()===Math.fround(0.1),'a float');"
        "['tspan','textPath'].forEach(function(n){var e=document.createElementNS(NS,n);e.setAttribute('data-length','3');"
        "  assert(e.getComputedTextLength()===3,n)});"
        "assert(typeof P.getComputedTextLength==='function'&&P.getComputedTextLength.length===0&&"
        "  !Object.getOwnPropertyDescriptor(SVGGraphicsElement.prototype,'getComputedTextLength'),'on SVGTextContentElement');"
        "var r=document.createElementNS(NS,'rect');assert(!('getComputedTextLength' in r),'not a shape\\'s');"
        "throws('TypeError',()=>P.getComputedTextLength.call(r));"
        "throws('TypeError',()=>P.getComputedTextLength.call(document.body));"
        "t.setAttribute('data-box','refuse');throws('InvalidStateError',()=>t.getComputedTextLength());"
        "t.setAttribute('data-why','limit');throws('QuotaExceededError',()=>t.getComputedTextLength());",
        "getComputedTextLength: the provider's length as a float, its brand and its refusals");
    check(calls == 6, "svg measure: each getComputedTextLength asks the provider once");
    fixture_free(&f);
}
