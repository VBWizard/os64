// getBBox, getComputedTextLength, the per-character members, createSVGRect,
// createSVGPoint, SVGRect and SVGPoint against a fake measure provider: an
// element's box is its data-box attribute ("x y w h"), its length
// data-length, and its characters data-chars of them, character i at
// (10i, 20) with an advance of 10 and the extent (10i, 5, 10, 20);
// data-box="refuse" answers the reason in data-why. What a real layout
// answers is the scripted host's (test_yonder_svg_measure.inc) and the SVG
// host's (test_yonder_svg_text_measure.inc).
static os64_geometry_status_t dom_measure_provider(void *opaque, const os64_html_node_t *node,
    const os64_dom_svg_query_t *query, const os64_geometry_memory_t *memory, bool (*cancelled)(void *),
    void *cancel_context, os64_dom_svg_answer_t *box, os64_dom_geometry_stats_t *cost)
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
    *box = (os64_dom_svg_answer_t){.none = true, .at = -1};
    if (query->ask == OS64_DOM_SVG_BOX) {
        if (a && a->value) sscanf(a->value, "%lf %lf %lf %lf", &box->x, &box->y, &box->width, &box->height);
        const os64_html_attr_t *length = os64_html_attr(node, "data-length");
        if (length && length->value) sscanf(length->value, "%lf", &box->length);
        return OS64_GEOMETRY_OK;
    }
    const os64_html_attr_t *chars = os64_html_attr(node, "data-chars");
    if (chars && chars->value) sscanf(chars->value, "%u", &box->chars);
    box->none = (query->ask == OS64_DOM_SVG_CHAR || query->ask == OS64_DOM_SVG_SUBSTRING) &&
                query->index >= box->chars;
    if (box->none) return OS64_GEOMETRY_OK;
    if (query->ask == OS64_DOM_SVG_CHAR) {
        double x = 10.0 * query->index;
        *box = (os64_dom_svg_answer_t){x, 5, 10, 20, 0, {x, 20}, {x + 10, 20}, box->chars, false, -1};
    } else if (query->ask == OS64_DOM_SVG_SUBSTRING) {
        uint32_t left = box->chars - query->index;
        box->length = 10.0 * (query->count < left ? query->count : left);
    } else if (query->ask == OS64_DOM_SVG_AT && query->y >= 5 && query->y < 25 && query->x >= 0 &&
               query->x < 10.0 * box->chars) {
        box->at = (int32_t)(query->x / 10);
    }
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
    calls = 0;
    dom_script(&f, STORAGE_ASSERT
        "var NS='http://www.w3.org/2000/svg',P=SVGTextContentElement.prototype;"
        "var t=document.createElementNS(NS,'text');t.setAttribute('data-chars','5');"
        "assert(t.getNumberOfChars()===5,'the provider\\'s count');"
        "var p=t.getStartPositionOfChar(1);"
        "assert(p instanceof SVGPoint&&String(p)==='[object SVGPoint]'&&!(p instanceof DOMPoint),'an SVGPoint, no DOMPoint');"
        "assert(p.x===10&&p.y===20,'the start');assert(t.getEndPositionOfChar(1).x===20,'the end');"
        "var e=t.getExtentOfChar(2);assert(e instanceof SVGRect&&e.x===20&&e.y===5&&e.width===10&&e.height===20,'the extent');"
        "assert(t.getRotationOfChar(4)===0,'no rotation');"
        "assert(p!==t.getStartPositionOfChar(1),'a fresh one each read');p.x=7;assert(t.getStartPositionOfChar(1).x===10,'a write does not reach the element');"
        "['getStartPositionOfChar','getEndPositionOfChar','getExtentOfChar','getRotationOfChar'].forEach(function(n){"
        "  throws('IndexSizeError',()=>t[n](5));throws('IndexSizeError',()=>t[n](-1));throws('TypeError',()=>t[n]());"
        "  assert(P[n].length===1,n+' takes one')});"
        "assert(t.getStartPositionOfChar(4294967296).x===0&&t.getStartPositionOfChar(NaN).x===0&&t.getStartPositionOfChar(1.9).x===10,'an unsigned long');"
        "assert(t.getSubStringLength(0,5)===50&&t.getSubStringLength(1,2)===20&&t.getSubStringLength(3,99)===20,'the provider\\'s length, clamped');"
        "assert(t.getSubStringLength(2,0)===0&&t.getSubStringLength(0,-1)===50&&t.getSubStringLength(1.7,1.2)===10,'unsigned longs');"
        "throws('IndexSizeError',()=>t.getSubStringLength(5,0));throws('IndexSizeError',()=>t.getSubStringLength(-1,1));"
        "throws('TypeError',()=>t.getSubStringLength(1));throws('TypeError',()=>t.getSubStringLength());"
        "try{t.getSubStringLength(1)}catch(x){assert(x.message===\"Failed to execute 'getSubStringLength' on 'SVGTextContentElement': 2 arguments required, but only 1 present.\",x.message)}"
        "assert(t.getCharNumAtPosition({x:25,y:10})===2&&t.getCharNumAtPosition(new DOMPoint(15,10))===1,'a hit');"
        "assert(t.getCharNumAtPosition()===-1&&t.getCharNumAtPosition(null)===-1&&t.getCharNumAtPosition({x:25,y:40})===-1,'a miss');"
        "throws('TypeError',()=>t.getCharNumAtPosition(5));"
        "var s=document.createElementNS(NS,'svg');var o=s.createSVGPoint();o.x=35;o.y=10;"
        "assert(t.getCharNumAtPosition(o)===3,'an SVGPoint is a point');"
        "assert(t.selectSubString(1,2)===undefined,'selects nothing');throws('IndexSizeError',()=>t.selectSubString(5,1));"
        "throws('TypeError',()=>t.selectSubString());"
        "var lengths={getNumberOfChars:0,getSubStringLength:2,getCharNumAtPosition:0,selectSubString:2};"
        "for(var n in lengths)assert(typeof P[n]==='function'&&P[n].length===lengths[n],n);"
        "['tspan','textPath'].forEach(function(n){var x=document.createElementNS(NS,n);x.setAttribute('data-chars','2');"
        "  assert(x.getNumberOfChars()===2,n)});"
        "var r=document.createElementNS(NS,'rect');assert(!('getNumberOfChars' in r)&&!('getNumberOfChars' in document.createElementNS(NS,'a')),'text content alone');"
        "throws('TypeError',()=>P.getNumberOfChars.call(r));throws('TypeError',()=>P.getExtentOfChar.call(s,0));"
        "throws('TypeError',()=>P.getSubStringLength.call(r));"
        "t.setAttribute('data-chars','0');assert(t.getNumberOfChars()===0,'none');throws('IndexSizeError',()=>t.getStartPositionOfChar(0));"
        "t.setAttribute('data-box','refuse');throws('InvalidStateError',()=>t.getNumberOfChars());"
        "t.setAttribute('data-why','limit');throws('QuotaExceededError',()=>t.getExtentOfChar(0));",
        "the per-character members: the provider's answers, unsigned longs, IndexSizeError, brands and refusals");
    // 40 reads reach the provider; a missing argument and a wrong receiver
    // are refused before it is asked.
    check(calls == 40, "svg measure: each per-character member asks the provider once");
    dom_script(&f, STORAGE_ASSERT
        "var NS='http://www.w3.org/2000/svg';var s=document.createElementNS(NS,'svg');var p=s.createSVGPoint();"
        "assert(p instanceof SVGPoint&&p.x===0&&p.y===0,'createSVGPoint');"
        "assert(SVGSVGElement.prototype.createSVGPoint.length===0&&!('createSVGPoint' in document.createElementNS(NS,'g')));"
        "throws('TypeError',()=>SVGSVGElement.prototype.createSVGPoint.call(document.createElementNS(NS,'g')));"
        "assert(Object.getOwnPropertyNames(SVGPoint.prototype).sort().join()==='constructor,matrixTransform,x,y',"
        "  Object.getOwnPropertyNames(SVGPoint.prototype).join());"
        "throws('TypeError',()=>new SVGPoint());"
        "p.x=0.1;assert(p.x===Math.fround(0.1),'a float');p.y='7';assert(p.y===7,'ToNumber');"
        "throws('TypeError',()=>{p.x='abc'});throws('TypeError',()=>{p.y=Infinity});throws('TypeError',()=>{p.x=1e40});"
        "try{p.y=NaN}catch(e){assert(e.message===\"Failed to set the 'y' property on 'SVGPoint': The provided float value is non-finite.\",e.message)}"
        "assert(JSON.stringify(p)==='{}','no toJSON');"
        "['x','y'].forEach(function(n){var d=Object.getOwnPropertyDescriptor(SVGPoint.prototype,n);"
        "  assert(d&&typeof d.get==='function'&&typeof d.set==='function'&&d.enumerable&&d.configurable,n);"
        "  throws('TypeError',()=>d.get.call({}));});"
        "var m=SVGPoint.prototype.matrixTransform;assert(typeof m==='function'&&m.length===1,'matrixTransform');"
        "[[],[undefined],[null],[{}],[{a:1,b:0,c:0,d:1,e:0,f:0}],[5],[p]].forEach(function(a,i){"
        "  throws('TypeError',()=>p.matrixTransform.apply(p,a))});"
        "throws('TypeError',()=>m.call({},{}));"
        "try{p.matrixTransform()}catch(e){assert(e.message===\"Failed to execute 'matrixTransform' on 'SVGPoint': 1 argument required, but only 0 present.\",e.message)}"
        "try{p.matrixTransform({})}catch(e){assert(e.message===\"Failed to execute 'matrixTransform' on 'SVGPoint': parameter 1 is not of type 'SVGMatrix'.\",e.message)}",
        "SVGPoint and createSVGPoint: members, floats, and matrixTransform refused");
    fixture_free(&f);
}
