/* THE NAME-ONLY INTERFACES (libdom/name_only.c, LIBDOM.md § The name-only
 * interfaces): SVG's, held to a browser's capture kept in the tree,
 * tools/svg_captures/svg_interfaces_headless159.txt, which its page
 * svg_interfaces.html beside it made. Every SVG name on window is the
 * capture's and every name of the capture is on window, with its parent,
 * its prototype's parent, its length, its tag, its window property's flags,
 * what `new` throws and its constants on both objects; and every tag of
 * the capture's `T` lines is made as the interface it names. The capture's
 * members (`P` lines) are checked for `constructor` and the constants
 * alone, and an own name of ours must be one the capture lists: members
 * arrive in the slices that make them work. Then the ways an element comes
 * to be, and a frame's binding, which has interfaces of its own. Run with
 * the name-only part. */

#define NAME_ONLY_CAPTURE "tools/svg_captures/svg_interfaces_headless159.txt"
#define NAME_ONLY_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}"

/* The checks of every capture line, run as a script over the capture's
 * text in `capture`; `exact` is set when the binding speaks Chrome's error
 * dialect, whose message the capture holds. */
static const char kNameOnlyCheck[] = NAME_ONLY_ASSERT
    "var I={},S={},P={},Y={},T=[],R=[],count=-1;"
    "capture.split('\\n').forEach(function(l){var m;"
    "if((m=/^COUNT (\\d+)$/.exec(l)))count=+m[1];"
    "else if((m=/^I (\\S+) parent=(\\S+) length=(\\d+) new=(\\w+):(.*) window=(\\S+) tag=(\\S+) protoParent=(\\S+)$/.exec(l)))"
    "I[m[1]]={parent:m[2],length:+m[3],error:m[4],message:m[5],window:m[6],tag:m[7],protoParent:m[8]};"
    "else if((m=/^S (\\S+) (\\S+) (\\S+) (\\S+)$/.exec(l)))(S[m[1]]=S[m[1]]||[]).push({name:m[2],kind:m[3],flags:m[4]});"
    "else if((m=/^P (\\S+) (\\S+) (\\S+) (\\S+)$/.exec(l)))(P[m[1]]=P[m[1]]||[]).push({name:m[2],kind:m[3],flags:m[4]});"
    "else if((m=/^Y (\\S+) (\\S+) (.*) (\\S+)$/.exec(l)))(Y[m[1]]=Y[m[1]]||[]).push({name:m[2],kind:m[3],flags:m[4]});"
    "else if((m=/^T (\\S+) (\\S+)$/.exec(l)))T.push({tag:m[1],name:m[2]});"
    "else if((m=/^R (\\w+) === (\\w+): (\\w+)$/.exec(l)))R.push(m);});"
    "var names=Object.keys(I);"
    "assert(count===97&&names.length===count,'the capture read whole: '+names.length);"
    "assert(T.length>90&&R.length===3,'its tags and its reads');"
    /* No name drifts: window's SVG names are the capture's, both ways. */
    "var ours=Object.getOwnPropertyNames(window).filter(function(n){return /^SVG/.test(n)}).sort();"
    "assert(ours.join()===names.slice().sort().join(),'window has '+ours.length+' SVG names: '+"
    "ours.filter(function(n){return !I[n]}).concat(names.filter(function(n){return ours.indexOf(n)<0}).map(function(n){return 'no '+n})).join());"
    "function flags(d){return (d.enumerable?'e':'-')+(d.configurable?'c':'-')+('writable' in d?(d.writable?'w':'-'):'')}"
    "function value(kind){return kind.slice(6)}"
    "names.forEach(function(n){var X=window[n],c=I[n],d=Object.getOwnPropertyDescriptor(window,n);"
    "assert(typeof X==='function'&&flags(d)===c.window,n+': on window as '+flags(d));"
    "var parent=Object.getPrototypeOf(X);"
    "assert((parent===Function.prototype?'Function.prototype':parent.name)===c.parent,n+': its parent');"
    "assert(parent===Function.prototype||parent===window[c.parent],n+': its parent is the window\\'s');"
    "var pp=Object.getPrototypeOf(X.prototype);"
    "assert((pp===Object.prototype?'Object.prototype':pp.constructor.name)===c.protoParent,n+': its prototype\\'s parent');"
    "assert(pp===Object.prototype||pp===window[c.protoParent].prototype,n+': the window\\'s prototype');"
    "assert(X.length===c.length&&X.name===n,n+': its length and name');"
    "var made='constructs';try{new X()}catch(e){made=e.name+':'+e.message}"
    "assert(made===c.error+':'+(exact?c.message:'Illegal constructor'),n+': new: '+made);"
    "made='constructs';try{X()}catch(e){made=e.name}assert(made==='TypeError',n+': called');"
    "assert(X.prototype[Symbol.toStringTag]===c.tag&&Object.prototype.toString.call(X.prototype)==='[object '+c.tag+']',n+': its tag');"
    /* The constructor's own names are the capture's, with their values and flags. */
    "var own=Object.getOwnPropertyNames(X).filter(function(p){return p!=='length'&&p!=='name'&&p!=='prototype'});"
    "var listed=(S[n]||[]).map(function(s){return s.name});"
    "assert(own.sort().join()===listed.slice().sort().join(),n+': the constructor\\'s own names '+own.join());"
    "(S[n]||[]).forEach(function(s){var sd=Object.getOwnPropertyDescriptor(X,s.name);"
    "assert(String(sd.value)===value(s.kind)&&typeof sd.value==='number'&&flags(sd)===s.flags,n+'.'+s.name+' on the constructor');});"
    /* The prototype: constructor and constants as the capture has them, and
     * no own name the capture does not list. */
    "var members=(P[n]||[]).map(function(p){return p.name});"
    "Object.getOwnPropertyNames(X.prototype).forEach(function(p){assert(members.indexOf(p)>=0,n+'.prototype.'+p+' is none of the capture\\'s');});"
    "(P[n]||[]).forEach(function(p){var pd=Object.getOwnPropertyDescriptor(X.prototype,p.name);"
    "if(p.kind==='constructor')assert(pd&&pd.value===X&&flags(pd)===p.flags,n+'.prototype.constructor');"
    "else if(/^const=/.test(p.kind))assert(pd&&String(pd.value)===value(p.kind)&&pd.value===X[p.name]&&flags(pd)===p.flags,n+'.prototype.'+p.name);});"
    "Object.getOwnPropertySymbols(X.prototype).forEach(function(s){"
    "assert((Y[n]||[]).some(function(y){return y.name===s.description}),n+': '+String(s)+' is none of the capture\\'s');});"
    "(Y[n]||[]).forEach(function(y){if(y.name!=='Symbol.toStringTag')return;"
    "var yd=Object.getOwnPropertyDescriptor(X.prototype,Symbol.toStringTag);"
    "assert(yd&&'const='+yd.value===y.kind&&flags(yd)===y.flags,n+': its tag\\'s flags');});});"
    /* Every tag is made as the capture's interface, exact in case. */
    "var NS='http://www.w3.org/2000/svg';"
    "T.forEach(function(t){var e=document.createElementNS(NS,t.tag);"
    "assert(e.constructor.name===t.name&&Object.getPrototypeOf(e)===window[t.name].prototype,t.tag+' is made as '+e.constructor.name);"
    "assert(e instanceof SVGElement&&e.localName===t.tag&&Object.prototype.toString.call(e)==='[object '+t.name+']',t.tag+': an SVG element');});"
    "R.forEach(function(r){assert(String(window[r[1]]===window[r[2]])===r[3],r[1]+' is not '+r[2]);});";

static char *name_only_capture(size_t *length)
{
    FILE *file = fopen(NAME_ONLY_CAPTURE, "rb");
    if (!file) return NULL;
    char *text = NULL;
    if (fseek(file, 0, SEEK_END) == 0) {
        long size = ftell(file);
        if (size > 0 && fseek(file, 0, SEEK_SET) == 0 && (text = malloc((size_t)size + 1)) != NULL) {
            if (fread(text, 1, (size_t)size, file) == (size_t)size) {
                text[size] = 0;
                *length = (size_t)size;
            } else {
                free(text);
                text = NULL;
            }
        }
    }
    fclose(file);
    return text;
}

/* The capture as `capture` and the dialect as `exact`, on a fixture's window. */
static bool name_only_hand(DomFixture *f, const char *text, size_t length, bool exact)
{
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_context(f->runtime, OS64_JS_ABI_ID, &outcome);
    if (!ctx) return false;
    JSValue global = JS_GetGlobalObject(ctx);
    bool ok = JS_SetPropertyStr(ctx, global, "capture", JS_NewStringLen(ctx, text, length)) >= 0 &&
              JS_SetPropertyStr(ctx, global, "exact", JS_NewBool(ctx, exact)) >= 0;
    JS_FreeValue(ctx, global);
    return ok;
}

/* A binding over a document of our own, as fixture_configured makes one. */
static DomFixture name_only_fixture(const char *html)
{
    DomFixture f = {0};
    os64_html_options_t html_options = os64_html_options_default();
    html_options.charset = "utf-8";
    os64_html_parser_t *parser = os64_html_parser_new(&html_options);
    if (!parser) return f;
    os64_html_parser_feed(parser, html, strlen(html));
    f.document = os64_html_parser_finish(parser);
    f.state = os64_page_state_create(f.document, 0);
    os64_js_config_t config = fixture_config();
    f.runtime = create_fixture(&config);
    if (f.runtime && f.state) {
        os64_js_outcome_t outcome;
        f.binding = os64_dom_create(f.runtime, f.document, f.state, NULL, &outcome);
    }
    return f;
}

static void dom_name_only_frame_cases(void)
{
    ChildInstallFixture f;
    int policy = OS64_JS_TEARDOWN_FATAL;
    if (!child_install_open(&f, policy, true)) {
        child_install_close(&f, policy);
        return;
    }
    os64_js_outcome_t out;
    f.pending = child_install_document();
    os64_dom_child_t child = child_install_attempt(&f, &out);
    check(child.state == OS64_DOM_CHILD_ACTIVE && child.consumed, "name-only: a frame's binding installed");
    child_install_unconsumed(&f.pending, child);
    if (child.state == OS64_DOM_CHILD_ACTIVE) {
        JSContext *top = os64_js_realm_context(f.parent, OS64_JS_ABI_ID, &out);
        JSContext *framed = os64_js_realm_context(child.realm, OS64_JS_ABI_ID, &out);
        JSValue global = JS_GetGlobalObject(top);
        check(JS_SetPropertyStr(top, global, "kid", JS_GetGlobalObject(framed)) >= 0,
              "name-only: the frame's window handed to the top one");
        JS_FreeValue(top, global);
        realm_script(f.parent, NAME_ONLY_ASSERT
            "var NS='http://www.w3.org/2000/svg';"
            "assert(kid.SVGCircleElement!==SVGCircleElement&&kid.SVGLength!==SVGLength,'each window its own interfaces');"
            "assert(kid.SVGCircleElement.prototype!==SVGCircleElement.prototype,'and its own prototypes');"
            "assert(Object.getPrototypeOf(kid.SVGGeometryElement)===kid.SVGGraphicsElement&&"
            "Object.getPrototypeOf(kid.SVGGraphicsElement)===kid.SVGElement,'the frame\\'s parents are its own');"
            "var mine=document.createElementNS(NS,'circle'),theirs=kid.document.createElementNS(NS,'circle');"
            "assert(mine instanceof SVGCircleElement&&!(mine instanceof kid.SVGCircleElement),'the top window\\'s circle');"
            "assert(theirs instanceof kid.SVGCircleElement&&!(theirs instanceof SVGCircleElement),'the frame\\'s circle');"
            "kid.document.body.innerHTML='<svg><rect/></svg>';var r=kid.document.body.firstChild.firstChild;"
            "assert(Object.getPrototypeOf(r)===kid.SVGRectElement.prototype,'a node the frame\\'s parser made');"
            "assert(typeof r.isPointInFill==='function'&&r.isPointInFill===kid.SVGGeometryElement.prototype.isPointInFill,"
            "'and its isPointInFill is the frame\\'s');"
            "assert(r.getBBox===kid.SVGGraphicsElement.prototype.getBBox&&r.getBBox!==SVGGraphicsElement.prototype.getBBox,"
            "'its getBBox is the frame\\'s');"
            "var made=kid.document.body.firstChild.createSVGRect();"
            "assert(made instanceof kid.SVGRect&&!(made instanceof SVGRect),'and an SVGRect it makes is the frame\\'s');"
            "var number=Object.getOwnPropertyDescriptor(SVGGeometryElement.prototype,'pathLength').get.call(r);"
            "assert(number instanceof kid.SVGAnimatedNumber&&number===r.pathLength,"
            "'its pathLength is the frame\\'s through the top window\\'s getter');"
            "delete window.kid;",
            "name-only: a frame's binding has its own interfaces, and a node of each is an instance of its own");
    }
    child_install_close(&f, policy);
}

static void dom_name_only_cases(void)
{
    size_t length = 0;
    char *text = name_only_capture(&length);
    check(text != NULL, "name-only: the capture " NAME_ONLY_CAPTURE " is read");
    if (!text) return;
    /* Twice: under the default agent, whose illegal constructor says only
     * that, and under Chrome's, whose message the capture holds. */
    for (int exact = 0; exact < 2; exact++) {
        DomFixture f = fixture_new(NULL);
        if (!fixture_ready(&f)) break;
        if (exact) {
            chrome_agent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
                           "Chrome/159.0.0.0 Safari/537.36";
            os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        }
        check(name_only_hand(&f, text, length, exact), "name-only: the capture handed to the page");
        dom_script(&f, kNameOnlyCheck, exact ? "name-only: the capture, under Chrome's agent"
                                             : "name-only: the capture, under the default agent");
        fixture_free(&f);
    }
    free(text);
    /* With the switch off, no interface is on window, and an element is
     * still made as its tag's prototype: the chains do not move with it. */
    os64_dom_options_t classic = os64_dom_default_options();
    classic.modern = false;
    DomFixture f = fixture_new(&classic);
    if (fixture_ready(&f)) {
        dom_script(&f, NAME_ONLY_ASSERT
            "assert(typeof SVGCircleElement==='undefined'&&typeof SVGLength==='undefined','no name on window');"
            "var div=document.createElement('div');div.innerHTML='<svg><circle/><g/><unknown/></svg>';"
            "var kids=div.firstChild.childNodes,root=Object.getPrototypeOf(kids[2]);"
            "function up(o,n){while(n--)o=Object.getPrototypeOf(o);return o}"
            "assert(up(kids[0],4)===root&&up(kids[1],3)===root&&up(kids[0],3)===up(kids[1],2),"
            "'circle over geometry over graphics over SVGElement, g over graphics');",
            "name-only: with the switch off, the chains are there and the names are not");
        fixture_free(&f);
    }
    /* Each way an element comes to be. */
    f = name_only_fixture("<!doctype html><html><head><title>t</title></head><body>"
                          "<svg id=s><circle id=c /><clippath id=k /><CIRCLE id=u />"
                          "<foreignObject><p id=p>x</p></foreignObject></svg>"
                          "<math><mi id=m>x</mi></math></body></html>");
    if (fixture_ready(&f)) {
        os64_dom_set_svg_hit(f.binding, dom_hit_provider, NULL);
        dom_script(&f, NAME_ONLY_ASSERT
            "var NS='http://www.w3.org/2000/svg';function is(e,X){return Object.getPrototypeOf(e)===X.prototype}"
            /* The document's parser, which adjusts SVG's tag names in HTML text. */
            "var c=document.getElementById('c'),k=document.getElementById('k'),u=document.getElementById('u');"
            "assert(is(document.getElementById('s'),SVGSVGElement)&&is(c,SVGCircleElement),'the parser: svg and circle');"
            "assert(k.localName==='clipPath'&&is(k,SVGClipPathElement),'the parser: clippath is clipPath');"
            "assert(u.localName==='circle'&&is(u,SVGCircleElement),'the parser: CIRCLE in HTML text is circle');"
            "assert(is(document.getElementById('p'),HTMLParagraphElement),'the parser: HTML inside foreignObject');"
            "assert(document.getElementById('m').constructor===MathMLElement,'the parser: MathML is MathMLElement');"
            /* createElementNS, exact in case; an HTML element is unchanged. */
            "assert(is(document.createElementNS(NS,'clipPath'),SVGClipPathElement),'createElementNS: clipPath');"
            "assert(is(document.createElementNS(NS,'clippath'),SVGElement)&&is(document.createElementNS(NS,'CIRCLE'),SVGElement),"
            "'createElementNS: a wrong case is SVGElement');"
            "assert(is(document.createElementNS(NS,'svg:circle'),SVGCircleElement),'createElementNS: a prefix');"
            "var h=document.createElement('circle');"
            "assert(h instanceof HTMLElement&&!(h instanceof SVGElement),'createElement: circle in HTML is no SVG element');"
            "assert(is(document.body,HTMLBodyElement)&&is(document.createElement('div'),HTMLDivElement),'HTML is unchanged');"
            /* A clone, deep and shallow. */
            "var s=document.getElementById('s').cloneNode(true);"
            "assert(is(c.cloneNode(),SVGCircleElement)&&is(s,SVGSVGElement)&&is(s.querySelector('circle'),SVGCircleElement),'a clone');"
            "assert(is(s.querySelector('clipPath'),SVGClipPathElement),'a deep clone\\'s clipPath');"
            /* innerHTML, the fragment parser. */
            "var div=document.createElement('div');div.innerHTML='<svg><circle/><clippath/><linearGradient/></svg>';"
            "var sv=div.firstChild;assert(is(sv.childNodes[0],SVGCircleElement)&&is(sv.childNodes[1],SVGClipPathElement)&&"
            "is(sv.childNodes[2],SVGLinearGradientElement),'innerHTML');"
            /* DOMParser's HTML document, and an import from it. */
            "var doc=new DOMParser().parseFromString('<svg><circle/><path/></svg>','text/html');"
            "var dc=doc.querySelector('circle');assert(is(dc,SVGCircleElement),'DOMParser: its document\\'s circle');"
            "var imported=document.importNode(dc,true);assert(is(imported,SVGCircleElement)&&imported.ownerDocument===document,'an import');"
            "var adopted=document.adoptNode(doc.querySelector('path'));assert(is(adopted,SVGPathElement),'an adoption');"
            /* isPointInFill is the geometry's, and answers. */
            "assert(typeof c.isPointInFill==='function'&&c.isPointInFill===SVGGeometryElement.prototype.isPointInFill,'isPointInFill');"
            "assert(typeof c.isPointInFill({x:0,y:0})==='boolean'&&!('isPointInFill' in document.createElementNS(NS,'g')),"
            "'isPointInFill answers, and a group has none');",
            "name-only: the parser, createElementNS, a clone, innerHTML, DOMParser and an import make the tag's interface");
        fixture_free(&f);
    }
    dom_name_only_frame_cases();
}
