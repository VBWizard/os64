// getBBox, getComputedTextLength, the per-character members, createSVGRect,
// createSVGPoint, SVGRect and SVGPoint against a fake measure provider: an
// element's box is its data-box attribute ("x y w h"), its length
// data-length, and its characters data-chars of them, character i at
// (10i, 20) with an advance of 10 and the extent (10i, 5, 10, 20);
// data-box="refuse" answers the reason in data-why; getCTM's matrix is
// data-ctm ("a b c d e f") and getScreenCTM's data-sctm, all zeros where
// the attribute is absent (where the binding's own identity does not
// reach). What a real layout
// answers is the scripted host's (test_yonder_svg_measure.inc) and the SVG
// host's (test_yonder_svg_text_measure.inc).
#include "../userland/libdom/internal.h"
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
    if (query->ask == OS64_DOM_SVG_CTM || query->ask == OS64_DOM_SVG_SCREEN) {
        const os64_html_attr_t *m = os64_html_attr(node, query->ask == OS64_DOM_SVG_CTM ? "data-ctm" : "data-sctm");
        if (m && m->value) {
            double *v = box->matrix;
            sscanf(m->value, "%lf %lf %lf %lf %lf %lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
        }
        return OS64_GEOMETRY_OK;
    }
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
        *box = (os64_dom_svg_answer_t){x, 5, 10, 20, 0, {x, 20}, {x + 10, 20}, box->chars, false, -1,
                                       {1, 0, 0, 1, 0, 0}};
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
        "SVGPoint and createSVGPoint: members, floats, and matrixTransform refusing what is not an SVGMatrix");
    fixture_free(&f);
}

// SVGMatrix, SVGTransform and the SVGSVGElement factories against Chrome
// 159's answers (chrome_slice3.txt in the frames-f3 kit: the m., tf., pt.
// and prec. rows, each assert naming its row). mx() rounds as the probe's
// did, to four places.
#define SVG_MATRIX_PRELUDE STORAGE_ASSERT \
    "var NS='http://www.w3.org/2000/svg';var root=document.createElementNS(NS,'svg');" \
    "function r4(v){return String(Math.round(v*10000)/10000)}" \
    "function mx(m){return [m.a,m.b,m.c,m.d,m.e,m.f].map(r4).join()}" \
    "function msg(f){try{f()}catch(e){return e.name+': '+e.message}return 'no throw'}"
static void dom_svg_matrix_cases(void)
{
    DomFixture f = fixture_new(NULL);
    if (!fixture_ready(&f)) return;
    dom_script(&f, SVG_MATRIX_PRELUDE
        "assert(typeof SVGMatrix==='function'&&typeof SVGTransform==='function','kind');"
        "assert(Object.getOwnPropertyNames(SVGMatrix.prototype).filter(n=>n!=='constructor').sort().join(' ')==="
        "'a b c d e f flipX flipY inverse multiply rotate rotateFromVector scale scaleNonUniform skewX skewY translate',"
        "'kind.SVGMatrix.own');"
        "assert(Object.getOwnPropertyNames(SVGTransform.prototype).filter(n=>n!=='constructor').sort().join(' ')==="
        "'SVG_TRANSFORM_MATRIX SVG_TRANSFORM_ROTATE SVG_TRANSFORM_SCALE SVG_TRANSFORM_SKEWX SVG_TRANSFORM_SKEWY "
        "SVG_TRANSFORM_TRANSLATE SVG_TRANSFORM_UNKNOWN angle matrix setMatrix setRotate setScale setSkewX setSkewY "
        "setTranslate type','kind.SVGTransform.own');"
        "assert(['UNKNOWN','MATRIX','TRANSLATE','SCALE','ROTATE','SKEWX','SKEWY'].map(k=>SVGTransform['SVG_TRANSFORM_'+k]).join()"
        "==='0,1,2,3,4,5,6','kind.SVGTransform.consts');"
        /* The construct prefix is the V8 dialect's (chrome.c); this host's
           engine speaks the plain one. */
        "assert(/^TypeError: (Failed to construct 'SVGMatrix': )?Illegal constructor$/.test(msg(()=>new SVGMatrix())),'kind.new');"
        "var m=root.createSVGMatrix();"
        "assert(String(m)==='[object SVGMatrix]'&&mx(m)==='1,0,0,1,0,0','m.tag, m.init');"
        "assert(!(typeof DOMMatrix==='function'&&m instanceof DOMMatrix)&&m instanceof SVGMatrix,'m.isDOMMatrix, m.isSVGMatrix');"
        "assert(JSON.stringify(m)==='{}'&&root.createSVGMatrix()!==m,'m.json, m.again');"
        "m.a=2;m.e=7.5;assert(mx(m)==='2,0,0,1,7.5,0','m.write');m.a=1;m.e=0;"
        "m.b='3';assert(mx(m)==='1,3,0,1,0,0','m.write.str');m.b=0;"
        "assert(msg(()=>{m.b=NaN})===\"TypeError: Failed to set the 'b' property on 'SVGMatrix': The provided double value is non-finite.\",'m.write.nan');"
        "assert(msg(()=>{m.b=Infinity})===\"TypeError: Failed to set the 'b' property on 'SVGMatrix': The provided double value is non-finite.\",'m.write.inf');"
        "m.b=1e300;assert(mx(m)==='1,1e+300,0,1,0,0','m.write.big');"
        "m=root.createSVGMatrix();var t=m.translate(10,20),s=m.scale(2);"
        "assert(mx(t)==='1,0,0,1,10,20'&&mx(m)==='1,0,0,1,0,0'&&t!==m,'m.translate');"
        "assert(mx(s)==='2,0,0,2,0,0','m.scale');"
        "assert(mx(m.scaleNonUniform(2,3))==='2,0,0,3,0,0','m.scaleNonUniform');"
        "assert(mx(m.rotate(30))==='0.866,0.5,-0.5,0.866,0,0','m.rotate');"
        "assert(mx(m.rotateFromVector(1,1))==='0.7071,0.7071,-0.7071,0.7071,0,0','m.rotateFromVector');"
        "[[0,1],[0,0]].forEach(a=>assert(msg(()=>m.rotateFromVector(a[0],a[1]))==="
        "\"InvalidAccessError: Failed to execute 'rotateFromVector' on 'SVGMatrix': Arguments cannot be zero.\",'m.rotateFromVector0 '+a));"
        "assert(mx(m.flipX())==='-1,0,0,1,0,0'&&mx(m.flipY())==='1,0,0,-1,0,0','m.flipX, m.flipY');"
        "assert(mx(m.skewX(30))==='1,0,0.5774,1,0,0'&&mx(m.skewY(30))==='1,0.5774,0,1,0,0','m.skewX, m.skewY');"
        "assert(mx(m.skewX(90))==='1,0,16331239353195370,1,0,0',mx(m.skewX(90))+' m.skewX90');"
        "assert(mx(t.multiply(s))==='2,0,0,2,10,20'&&mx(s.multiply(t))==='2,0,0,2,20,40','m.multiply, m.multiply.order');"
        "var notm=\"TypeError: Failed to execute 'multiply' on 'SVGMatrix': parameter 1 is not of type 'SVGMatrix'.\";"
        "assert(msg(()=>t.multiply({a:2,d:2}))===notm,'m.multiply.dict');"
        "if(typeof DOMMatrix==='function')assert(msg(()=>t.multiply(new DOMMatrix([2,0,0,2,0,0])))===notm,'m.multiply.dom');"
        "assert(msg(()=>t.multiply())===\"TypeError: Failed to execute 'multiply' on 'SVGMatrix': 1 argument required, but only 0 present.\",'m.multiply.none');"
        "assert(mx(t.multiply(s).inverse())==='0.5,0,0,0.5,-5,-10','m.inverse');"
        "var z=root.createSVGMatrix();z.a=0;z.d=0;"
        "assert(msg(()=>z.inverse())===\"InvalidStateError: Failed to execute 'inverse' on 'SVGMatrix': The matrix is not invertible.\",'m.inverse.singular');"
        "assert(msg(()=>m.translate(NaN,1))===\"TypeError: Failed to execute 'translate' on 'SVGMatrix': The provided float value is non-finite.\",'m.translate.nan');"
        "assert(msg(()=>m.translate())===\"TypeError: Failed to execute 'translate' on 'SVGMatrix': 2 arguments required, but only 0 present.\",'m.translate.none');"
        "assert(mx(m.translate(10,0).rotate(90).scale(2))==='0,2,-2,0,10,0','m.chain');"
        "assert(['transformPoint','toFloat32Array','is2D','isIdentity','m11','preMultiplySelf','invertSelf','setMatrixValue','toJSON']"
        ".every(k=>!(k in m)),'m.domMethods');"
        "var m0=root.createSVGMatrix();"
        "assert(String(m0.translate(0.1,0).e)==='0.10000000149011612','prec.translate');"
        "var q=root.createSVGMatrix();q.a=0.1;assert(String(q.a)==='0.1','prec.a');"
        "assert(String(m0.rotate(30).a)+' '+String(m0.rotate(30).b)==='0.8660254037844387 0.49999999999999994','prec.rotate');"
        "assert(String(q.multiply(q).a)==='0.010000000000000002','prec.multiply');"
        "var P=SVGMatrix.prototype,lengths={translate:2,scale:1,scaleNonUniform:2,rotate:1,rotateFromVector:2,flipX:0,flipY:0,"
        "skewX:1,skewY:1,multiply:1,inverse:0};for(var n in lengths)assert(P[n].length===lengths[n],n+' length');"
        "throws('TypeError',()=>P.inverse.call({}));throws('TypeError',()=>Object.getOwnPropertyDescriptor(P,'a').get.call({}));",
        "SVGMatrix: Chrome 159's m. and prec. rows");
    dom_script(&f, SVG_MATRIX_PRELUDE
        "var m=root.createSVGMatrix();var p=root.createSVGPoint();p.x=1;p.y=2;"
        "var q=p.matrixTransform(m.translate(10,20).scale(2));"
        "assert(String(q)==='[object SVGPoint]'&&q.x===12&&q.y===24&&p.x===1&&p.y===2,'pt.svgm');"
        "var o=root.createSVGPoint();o.x=1;var r=o.matrixTransform(m.rotate(30));"
        "assert(String(r.x)+','+String(r.y)==='0.8660253882408142,0.5','pt.transform.prec');"
        "var nm=\"TypeError: Failed to execute 'matrixTransform' on 'SVGPoint': parameter 1 is not of type 'SVGMatrix'.\";"
        "assert(msg(()=>p.matrixTransform({a:1,b:0,c:0,d:1,e:0,f:0}))===nm,'pt.dict');"
        "if(typeof DOMMatrix==='function')assert(msg(()=>p.matrixTransform(new DOMMatrix()))===nm,'pt.dom');"
        "var x=root.createSVGTransform();"
        "assert(String(x)==='[object SVGTransform]'&&x.type===1&&x.angle===0&&mx(x.matrix)==='1,0,0,1,0,0','tf.new');"
        "x.setTranslate(3,4);assert(x.type===2&&x.angle===0&&mx(x.matrix)==='1,0,0,1,3,4','tf.translate');"
        "x=root.createSVGTransform();x.setScale(2,3);assert(x.type===3&&mx(x.matrix)==='2,0,0,3,0,0','tf.scale');"
        "x=root.createSVGTransform();x.setRotate(30,10,10);"
        "assert(x.type===4&&x.angle===30&&mx(x.matrix)==='0.866,0.5,-0.5,0.866,6.3397,-3.6603',mx(x.matrix)+' tf.rotate');"
        "x=root.createSVGTransform();x.setSkewX(30);assert(x.type===5&&x.angle===30&&mx(x.matrix)==='1,0,0.5774,1,0,0','tf.skewX');"
        "x=root.createSVGTransform();x.setSkewY(30);assert(x.type===6&&x.angle===30&&mx(x.matrix)==='1,0.5774,0,1,0,0','tf.skewY');"
        "x=root.createSVGTransform();x.setMatrix(m.translate(1,2));assert(x.type===1&&mx(x.matrix)==='1,0,0,1,1,2','tf.setMatrix');"
        "var ns=\"TypeError: Failed to execute 'setMatrix' on 'SVGTransform': parameter 1 is not of type 'SVGMatrix'.\";"
        "assert(msg(()=>x.setMatrix({e:5}))===ns,'tf.setMatrix.dict');"
        "if(typeof DOMMatrix==='function')assert(msg(()=>x.setMatrix(new DOMMatrix([1,0,0,1,6,7])))===ns,'tf.setMatrix.dom');"
        "x=root.createSVGTransform();var mm=x.matrix;mm.e=9;"
        "assert(x.type===1&&mx(x.matrix)==='1,0,0,1,9,0'&&mm===x.matrix,'tf.matrix.live');"
        "x=root.createSVGTransform();mm=x.matrix;x.setTranslate(4,4);assert(mx(mm)==='1,0,0,1,4,4','tf.matrix.afterSet');"
        "x=root.createSVGTransformFromMatrix(m.rotate(90));"
        "assert(x.type===1&&x.angle===0&&mx(x.matrix)==='0,1,-1,0,0,0','tf.fromMatrix');"
        "var src=m.translate(1,1);x=root.createSVGTransformFromMatrix(src);src.e=50;"
        "assert(mx(x.matrix)==='1,0,0,1,1,1','tf.fromMatrix.copy');"
        "var nf=\"TypeError: Failed to execute 'createSVGTransformFromMatrix' on 'SVGSVGElement': parameter 1 is not of type 'SVGMatrix'.\";"
        "assert(msg(()=>root.createSVGTransformFromMatrix({a:3}))===nf,'tf.fromMatrix.dict');"
        "if(typeof DOMMatrix==='function')assert(msg(()=>root.createSVGTransformFromMatrix(new DOMMatrix([1,0,0,1,2,3])))===nf,'tf.fromMatrix.dom');"
        "assert(msg(()=>root.createSVGTransformFromMatrix())===\"TypeError: Failed to execute 'createSVGTransformFromMatrix' on "
        "'SVGSVGElement': 1 argument required, but only 0 present.\",'tf.fromMatrix.none');"
        "x=root.createSVGTransform();x.setTranslate(0.1,0);assert(String(x.matrix.e)==='0.10000000149011612','prec.tf');"
        "x=root.createSVGTransform();x.setTranslate(3,4);x.matrix.a=2;"
        "assert(x.type+' '+x.angle+' '+mx(x.matrix)==='1 0 2,0,0,1,3,4','tf.type.afterWrite');"
        "x=root.createSVGTransform();x.setRotate(30,0,0);x.matrix.e=1;assert(x.type+' '+x.angle==='1 0','tf.rotate.thenWrite');"
        "var T=SVGTransform.prototype,tl={setMatrix:1,setTranslate:2,setScale:2,setRotate:3,setSkewX:1,setSkewY:1};"
        "for(var n in tl)assert(T[n].length===tl[n],n+' length');"
        "['type','angle','matrix'].forEach(n=>{var d=Object.getOwnPropertyDescriptor(T,n);assert(d.get&&!d.set,n+' read-only');"
        "throws('TypeError',()=>d.get.call({}))});"
        "var S=SVGSVGElement.prototype;"
        "assert(S.createSVGMatrix.length===0&&S.createSVGTransform.length===0&&S.createSVGTransformFromMatrix.length===1,'factory lengths');"
        "throws('TypeError',()=>S.createSVGMatrix.call(document.createElementNS(NS,'g')));"
        "assert(!('createSVGTransform' in document.createElementNS(NS,'rect')),'the factories are the svg element\\'s');",
        "SVGTransform, matrixTransform and the factories: Chrome 159's tf., pt. and prec. rows");
    // A tear-off and its transform outlive each other in either order, and
    // go together when neither is held, under ASan.
    dom_script(&f, SVG_MATRIX_PRELUDE
        "var a=root.createSVGTransform();a.setTranslate(1,2);window.keptMatrix=a.matrix;"
        "var b=root.createSVGTransform();b.matrix.e=3;window.keptTransform=b;"
        "var c=root.createSVGTransform();var cm=c.matrix;c.self=c;cm.self=cm;",
        "tear-offs made: a matrix kept alone, a transform kept alone, a pair dropped");
    JS_RunGC(f.binding->engine);
    d_safe_point(f.binding);
    dom_script(&f, SVG_MATRIX_PRELUDE
        "assert(mx(keptMatrix)==='1,0,0,1,1,2','the matrix held across a collection reads its transform');"
        "keptMatrix.e=7;assert(keptMatrix.e===7,'and writes it');"
        "assert(keptTransform.matrix.e===3&&keptTransform.matrix===keptTransform.matrix,'the transform kept alone keeps its tear-off');"
        "keptTransform.setScale(2,2);assert(keptTransform.matrix.a===2,'and its tear-off follows it');"
        "window.keptMatrix=null;window.keptTransform=null;",
        "tear-offs after a collection");
    JS_RunGC(f.binding->engine);
    d_safe_point(f.binding);
    // getCTM and getScreenCTM: the provider's matrix, a new SVGMatrix each
    // read, one call a read, brands and refusals before the provider.
    dom_script(&f, SVG_MATRIX_PRELUDE
        "throws('InvalidStateError',()=>root.getCTM());",
        "getCTM with no provider throws InvalidStateError");
    int calls = 0;
    os64_dom_set_svg_measure(f.binding, dom_measure_provider, &calls);
    dom_script(&f, SVG_MATRIX_PRELUDE
        "var r=document.createElementNS(NS,'rect');r.setAttribute('data-ctm','2 0 0 2 10 20');"
        "r.setAttribute('data-sctm','1 0.5 -0.5 1 3.25 4');"
        "var c=r.getCTM(),s=r.getScreenCTM();"
        "assert(c instanceof SVGMatrix&&mx(c)==='2,0,0,2,10,20','the provider\\'s CTM');"
        "assert(mx(s)==='1,0.5,-0.5,1,3.25,4','the provider\\'s screen CTM');"
        "assert(c!==r.getCTM(),'a new matrix each read');"
        "c.e=99;assert(r.getCTM().e===10,'a write does not reach the element');"
        "assert(mx(c.multiply(s))===mx(root.createSVGMatrix().translate(99,20).scale(2).multiply(s)),'an SVGMatrix like any, its write kept');"
        "var G=SVGGraphicsElement.prototype;"
        "assert(G.getCTM.length===0&&G.getScreenCTM.length===0,'lengths');"
        "assert('getCTM' in root&&'getCTM' in document.createElementNS(NS,'g')&&!('getCTM' in document.createElementNS(NS,'linearGradient')),'graphics elements');"
        "throws('TypeError',()=>G.getCTM.call(document.body));throws('TypeError',()=>G.getScreenCTM.call({}));"
        "r.setAttribute('data-box','refuse');throws('InvalidStateError',()=>r.getCTM());"
        "r.setAttribute('data-why','limit');throws('QuotaExceededError',()=>r.getScreenCTM());",
        "getCTM and getScreenCTM: the provider's matrices, fresh, brands and refusals");
    // Six reads reach the provider; the two wrong receivers do not.
    check(calls == 6,"svg measure: getCTM and getScreenCTM ask the provider once a read");
    fixture_free(&f);
}
