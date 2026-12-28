/* THE HANDLERS' PLACE (MEMBERS.md § Slice 3's design state):
 * GlobalEventHandlers' names on HTMLElement's, SVGElement's and
 * MathMLElement's prototypes, Document's and window, an accessor pair each,
 * and every other holder's (the body's, Document's own, window's own, the
 * media elements'), in the order Chrome 159 lists them
 * (tools/members/chrome159_handler_order.txt); each pair refusing a
 * receiver its interface does not cover; a content attribute a handler on
 * an HTML, SVG or MathML element alone; the handler types past the mask
 * (MEMBERS.md § Handler types beyond the mask); and MathMLElement whole. */

/* Each holder's on<type> names as yonder lists them against Chrome's, by
 * the names both have: "<holder>\t<same|differs>\t<names yonder has and
 * Chrome lacks>\t<ours>\t<theirs>", a line a holder. */
static char *members_handler_order(DomFixture *f)
{
    char *capture = members_file("chrome159_handler_order.txt");
    if (capture == NULL) return NULL;
    size_t cap = strlen(capture) * 2 + 4096, used = 0;
    char *source = malloc(cap);
    if (source == NULL) abort();
    /* Inside a function, so the page keeps no global named for the
     * capture: a global `chrome` would hold Chrome's own name down. */
    used += (size_t)snprintf(source + used, cap - used, "(function(){var chrome={};");
    char *at = capture, *line, holder[64];
    while ((line = members_line(&at)) != NULL) {
        char *names = strchr(line, '\t');
        if (names != NULL && members_field(line, 0, holder, sizeof(holder)))
            used += (size_t)snprintf(source + used, cap - used, "chrome['%s']='%s'.split(',');", holder, names + 1);
    }
    free(capture);
    snprintf(source + used, cap - used,
        "var holders={Element:Element.prototype,HTMLElement:HTMLElement.prototype,SVGElement:SVGElement.prototype,"
        "MathMLElement:MathMLElement.prototype,Document:Document.prototype,window:window,"
        "HTMLBodyElement:HTMLBodyElement.prototype,HTMLMediaElement:HTMLMediaElement.prototype,"
        "HTMLVideoElement:HTMLVideoElement.prototype},out=[];"
        "function on(o){return Object.getOwnPropertyNames(o).filter(function(k){return /^on/.test(k);});}"
        "Object.keys(holders).forEach(function(h){var ours=on(holders[h]),theirs=chrome[h],"
        "t=new Set(theirs),o=new Set(ours),a=ours.filter(function(k){return t.has(k);}).join(),"
        "b=theirs.filter(function(k){return o.has(k);}).join();"
        "out.push([h,a===b?'same':'differs',ours.filter(function(k){return !t.has(k);}).join(),a,b].join('\\t'));});"
        "var d=document.createElement('div');d.id='members-order';d.setAttribute('data-out',out.join('\\n'));"
        "document.body.appendChild(d);})();");
    char *result = NULL;
    if (dom_script(f, source, "members: the handlers' order")) {
        os64_html_node_t *node = native_id(f->document->document, "members-order");
        const os64_html_attr_t *attr = node != NULL ? os64_html_attr(node, "data-out") : NULL;
        if (attr != NULL) result = strdup(attr->value);
        if (node != NULL) dom_script(f, "document.getElementById('members-order').remove();", "members: order out");
    }
    free(source);
    return result;
}

/* Whether `holder`'s line in members_handler_order's report says the same
 * order and no name Chrome lacks. */
static bool members_order_same(const char *report, const char *holder)
{
    char want[96];
    snprintf(want, sizeof(want), "%s\tsame\t\t", holder);
    const char *at = report;
    while (at != NULL && *at != 0) {
        if (strncmp(at, want, strlen(want)) == 0) return true;
        at = strchr(at, '\n');
        if (at != NULL) at++;
    }
    fprintf(stderr, "members: %s's handlers are not Chrome's, in order:\n%s\n", holder, report);
    return false;
}

#define MEMBERS_HANDLER_BRAND \
    "var M='http://www.w3.org/1998/Math/MathML',S='http://www.w3.org/2000/svg';" \
    "var div=document.createElement('div'),svg=document.createElementNS(S,'g')," \
    "mi=document.createElementNS(M,'mi'),ux=document.createElementNS('urn:x','u');" \
    "function pair(o,k){return Object.getOwnPropertyDescriptor(o,k);}" \
    "var h=pair(HTMLElement.prototype,'onclick'),sv=pair(SVGElement.prototype,'onclick')," \
    "mm=pair(MathMLElement.prototype,'onclick'),dc=pair(Document.prototype,'onclick'),w=pair(window,'onclick');" \
    "assert(h&&sv&&mm&&dc&&w,'onclick on each holder');" \
    "assert(h.get!==sv.get&&sv.get!==mm.get&&h.get!==dc.get&&h.set!==sv.set,'a pair of its own each');" \
    "assert(h.get.name==='get onclick'&&sv.set.name==='set onclick'&&h.enumerable&&h.configurable);" \
    "assert(!Element.prototype.hasOwnProperty('onclick')&&!('onclick' in ux)&&ux.onclick===undefined,'none on Element');" \
    "function refused(f){try{f();}catch(e){assert(e instanceof TypeError,'a TypeError');return e.message;}" \
    "throw Error('no refusal');}" \
    "assert(h.get.call(div)===null&&sv.get.call(svg)===null&&mm.get.call(mi)===null&&dc.get.call(document)===null);" \
    "[svg,mi,ux,document,window].forEach(function(r){refused(function(){h.get.call(r);});" \
    "refused(function(){h.set.call(r,null);});});" \
    "[div,mi,document].forEach(function(r){refused(function(){sv.get.call(r);});});" \
    "[div,svg,document].forEach(function(r){refused(function(){mm.get.call(r);});});" \
    "[div,svg,window].forEach(function(r){refused(function(){dc.get.call(r);});});" \
    "refused(function(){w.get.call(div);});" \
    "refused(function(){pair(Document.prototype,'onreadystatechange').get.call(div);});" \
    "refused(function(){pair(HTMLBodyElement.prototype,'onpopstate').get.call(div);});" \
    "refused(function(){pair(Element.prototype,'onfullscreenchange').get.call(document);});" \
    "assert(pair(Element.prototype,'onfullscreenchange').get.call(ux)===null,'Element\\'s answers any element');" \
    "var message=refused(function(){h.get.call(svg);});"

/* The holders, the brand check and the attribute rule, under each agent. */
static void members_handler_place_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    char *report = members_handler_order(&f);
    check(report != NULL, "members: the handlers' order reports");
    if (report != NULL) {
        check(members_order_same(report, "Element"), "members: Element.prototype's handlers are Chrome's");
        check(members_order_same(report, "HTMLElement"), "members: HTMLElement's handlers, in Chrome's order");
        check(members_order_same(report, "SVGElement"), "members: SVGElement's handlers, in Chrome's order");
        check(members_order_same(report, "MathMLElement"), "members: MathMLElement's handlers, in Chrome's order");
        check(members_order_same(report, "Document"), "members: Document's handlers, in Chrome's order");
        check(members_order_same(report, "window"), "members: window's handlers, in Chrome's order");
        check(members_order_same(report, "HTMLBodyElement"), "members: a body's handlers, in Chrome's order");
        check(members_order_same(report, "HTMLMediaElement"), "members: a media element's own handlers, Chrome's");
        check(members_order_same(report, "HTMLVideoElement"), "members: a video's own handlers, Chrome's");
        if (getenv("MEMBERS_PRINT") != NULL) printf("MEMBERS-H\n%s\n", report);
        free(report);
    }
    dom_script(&f, MEMBERS_ASSERT
        "assert(Object.getOwnPropertyNames(Element.prototype).filter(function(k){return /^on/.test(k);}).join()==="
        "'onfullscreenchange,onfullscreenerror','Element keeps the fullscreen pair');"
        "assert(!window.hasOwnProperty('oncopy')&&HTMLElement.prototype.hasOwnProperty('oncopy')&&"
        "Document.prototype.hasOwnProperty('oncopy'),'the clipboard trio: the elements\\' and Document\\'s');"
        "assert(window.hasOwnProperty('onpagereveal')&&!HTMLBodyElement.prototype.hasOwnProperty('onpagereveal')&&"
        "!HTMLElement.prototype.hasOwnProperty('onpagereveal'),'pagereveal: window\\'s own');"
        "assert(Document.prototype.hasOwnProperty('onpointerlockchange')&&!window.hasOwnProperty('onpointerlockchange'));"
        "assert(Object.getOwnPropertyNames(HTMLMediaElement.prototype).filter(function(k){return /^on/.test(k);}).join()==="
        "'onencrypted,onwaitingforkey'&&Object.getOwnPropertyNames(HTMLVideoElement.prototype).filter(function(k){"
        "return /^on/.test(k);}).join()==='onenterpictureinpicture,onleavepictureinpicture','the media holders');"
        "assert(!HTMLAudioElement.prototype.hasOwnProperty('onenterpictureinpicture'),'a video\\'s alone');"
        "var hs=Object.getOwnPropertyNames(HTMLElement.prototype).filter(function(k){return /^on/.test(k);});"
        "assert(hs.join()===Object.getOwnPropertyNames(SVGElement.prototype).filter(function(k){return /^on/.test(k);}).join()&&"
        "hs.join()===Object.getOwnPropertyNames(MathMLElement.prototype).filter(function(k){return /^on/.test(k);}).join(),"
        "'the three element holders list the same names');",
        "members: the element holders");
    dom_script(&f, MEMBERS_ASSERT MEMBERS_HANDLER_BRAND
        "assert(message==='Expected an HTMLElement','yonder\\'s words: '+message);",
        "members: a handler's brand check, yonder's agent");
    /* The content attribute: an HTML, SVG or MathML element's is a
     * handler, another namespace's is an attribute and no more. */
    dom_script(&f, MEMBERS_ASSERT
        "window.L=[];var M='http://www.w3.org/1998/Math/MathML',S='http://www.w3.org/2000/svg';"
        "var made=[document.createElementNS(M,'mi'),document.createElementNS(S,'g'),document.createElementNS('urn:x','u'),"
        "document.createElementNS(null,'n'),document.createElement('p')];"
        "made.forEach(function(e,i){e.setAttribute('onclick','L.push('+i+')');document.body.appendChild(e);"
        "e.dispatchEvent(new Event('click'));});"
        "assert(L.join()==='0,1,4','a handler on HTML, SVG and MathML alone: '+L.join());"
        "var ux=document.createElementNS('urn:x','v');ux.setAttribute('onfullscreenchange','L.push(9)');"
        "assert(Object.getOwnPropertyDescriptor(Element.prototype,'onfullscreenchange').get.call(ux)===null,"
        "'nor Element\\'s pair');"
        "made.forEach(function(e){e.remove();});",
        "members: a handler content attribute, by namespace");
    /* The mask: an on<type> attribute counts only where it is a handler. */
    dom_script(&f,
        "var q=document.body.appendChild(document.createElementNS('urn:x','q'));q.setAttribute('id','mask-ux');"
        "q.setAttribute('onwaiting','1');",
        "members: a foreign handler attribute");
    os64_dom_handler_mask_t mask = os64_dom_handler_attributes(f.document);
    check((mask & os64_dom_handler_bit("waiting")) == 0, "members: a foreign element's attribute is no listener");
    dom_script(&f,
        "var r=document.body.appendChild(document.createElementNS('http://www.w3.org/1998/Math/MathML','mo'));"
        "r.setAttribute('onwaiting','1');",
        "members: a MathML handler attribute");
    mask = os64_dom_handler_attributes(f.document);
    check((mask & os64_dom_handler_bit("waiting")) != 0, "members: a MathML element's attribute is a listener");
    chrome_agent = MEMBERS_UA_CHROME;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, MEMBERS_ASSERT MEMBERS_HANDLER_BRAND
        "assert(message==='Illegal invocation','Blink\\'s words: '+message);",
        "members: a handler's brand check, Chrome's agent");
    chrome_agent = NULL;
    fixture_free(&f);
}

/* THE HANDLER TYPES PAST THE MASK (MEMBERS.md § Handler types beyond the
 * mask): a property and a content attribute each a handler the same way a
 * counted type's is, a content attribute only where Chrome makes one, the
 * body's redeclared names window's, and none of it in the mask. */
static void members_uncounted_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "window.L=[];var d=document.body.appendChild(document.createElement('div'));"
        "assert(d.ondblclick===null&&d.oncopy===null,'null before');"
        "var f=function(e){L.push('p'+e.type);};d.ondblclick=f;assert(d.ondblclick===f);"
        "var l=function(){L.push('l');};d.addEventListener('dblclick',l);"
        "d.dispatchEvent(new Event('dblclick'));d.ondblclick=null;d.dispatchEvent(new Event('dblclick'));"
        "assert(L.join()==='pdblclick,l,l','the property, in its place among the listeners: '+L.join());"
        "d.removeEventListener('dblclick',l);"
        "L=[];d.setAttribute('ondblclick','L.push(event.type)');d.dispatchEvent(new Event('dblclick'));"
        "assert(L.join()==='dblclick','the attribute fires: '+L.join());"
        "assert(typeof d.ondblclick==='function'&&d.ondblclick.name==='ondblclick','the attribute\\'s function: '+d.ondblclick);"
        "d.setAttribute('ondblclick','L.push(2)');d.dispatchEvent(new Event('dblclick'));"
        "d.removeAttribute('ondblclick');d.dispatchEvent(new Event('dblclick'));"
        "assert(L.join()==='dblclick,2'&&d.ondblclick===null,'a changed and a removed attribute: '+L.join());"
        "L=[];d.setAttribute('onbeforematch','L.push(1)');d.dispatchEvent(new Event('beforematch'));"
        "assert(L.length===0&&d.onbeforematch===null,'beforematch: no content attribute, as Chrome');"
        "d.onbeforematch=function(){L.push(2);};d.dispatchEvent(new Event('beforematch'));"
        "assert(L.join()==='2','but a property');"
        "L=[];var p=d.appendChild(document.createElement('p'));d.oncut=function(e){L.push(e.eventPhase);};"
        "p.dispatchEvent(new Event('cut',{bubbles:true}));assert(L.join()==='3','it bubbles to a handler');"
        "d.remove();",
        "members: an uncounted handler, property and attribute");
    dom_script(&f, MEMBERS_ASSERT
        "window.L=[];var b=document.body,f=function(){L.push('load');};"
        "b.onload=f;assert(window.onload===f&&b.onload===f,'the body\\'s onload is window\\'s');"
        "window.dispatchEvent(new Event('load'));assert(L.join()==='load');window.onload=null;"
        "var g=function(){};b.onscroll=g;assert(window.onscroll===g,'onscroll too');window.onscroll=null;"
        "b.onpageshow=g;assert(window.onpageshow===g&&b.onpageshow===g,'pageshow: window\\'s');window.onpageshow=null;"
        "b.ongamepadconnected=g;assert(window.ongamepadconnected===g,'the gamepad pair');window.ongamepadconnected=null;"
        "b.onclick=g;assert(window.onclick===null&&b.onclick===g,'onclick stays the body\\'s');b.onclick=null;"
        "L=[];b.setAttribute('onstorage','L.push(1)');window.dispatchEvent(new Event('storage'));"
        "assert(L.join()==='1'&&typeof window.onstorage==='function','a body\\'s onstorage attribute is window\\'s');"
        "b.removeAttribute('onstorage');"
        "L=[];b.setAttribute('onunload','L.push(1)');window.dispatchEvent(new Event('unload'));"
        "assert(L.join()==='1'&&typeof window.onunload==='function','a body\\'s onunload attribute is window\\'s');"
        "b.removeAttribute('onunload');",
        "members: the body's handlers are window's");
    /* A WindowEventHandlers name that is no GlobalEventHandlers one is a
     * handler attribute on a body alone, counted or not; the body's six
     * redeclared names are every element's own (the kit's wattr-*.txt:
     * Chrome 159 and Firefox 161 agree, except that Chrome compiles no
     * body attribute for the two rejection types, which HTML and Firefox
     * do, as yonder does). */
    dom_script(&f, MEMBERS_ASSERT
        "window.L=[];var S='http://www.w3.org/2000/svg',M='http://www.w3.org/1998/Math/MathML';"
        "var svg=document.body.appendChild(document.createElementNS(S,'svg'));"
        "var els={div:document.body.appendChild(document.createElement('div')),"
        "g:svg.appendChild(document.createElementNS(S,'g')),"
        "mi:document.body.appendChild(document.createElementNS(M,'mi'))};"
        "var win=['popstate','hashchange','message','messageerror','online','offline','languagechange',"
        "'unhandledrejection','rejectionhandled','afterprint','beforeprint','beforeunload','pagehide','pageshow','storage'];"
        "Object.keys(els).forEach(function(k){var e=els[k];win.forEach(function(t){"
        "L=[];e.setAttribute('on'+t,'L.push(1)');e.dispatchEvent(new Event(t));"
        "assert(L.length===0,k+' on'+t+': no handler');assert(!(('on'+t) in e),k+' has no on'+t);"
        "assert(window['on'+t]===null,k+' on'+t+' is not window\\'s');e.removeAttribute('on'+t);});"
        "['load','error','focus','blur','resize','scroll'].forEach(function(t){"
        "L=[];e.setAttribute('on'+t,'L.push(1)');e.dispatchEvent(new Event(t));"
        "assert(L.join()==='1'&&typeof e['on'+t]==='function',k+' on'+t+': its own handler');e.removeAttribute('on'+t);});});"
        "var b=document.body;['popstate','hashchange','message','messageerror','online','offline','languagechange',"
        "'unhandledrejection','rejectionhandled',"
        "'afterprint','beforeprint','beforeunload','pagehide','pageshow','storage'].forEach(function(t){"
        "L=[];b.setAttribute('on'+t,'L.push(1)');b.dispatchEvent(new Event(t));"
        "assert(L.length===0,'the body\\'s on'+t+' is not its own');"
        "window.dispatchEvent(new Event(t));"
        "assert(L.join()==='1'&&typeof window['on'+t]==='function',"
        "'the body\\'s on'+t+' attribute is window\\'s');b.removeAttribute('on'+t);});"
        "svg.remove();els.div.remove();els.mi.remove();",
        "members: a window-only handler's attribute, on a body alone");
    dom_script(&f,
        "var w=document.body.appendChild(document.createElement('div'));w.id='mask-win';"
        "w.setAttribute('onpopstate','1');w.setAttribute('onmessage','1');",
        "members: window-only handler attributes on a div");
    check((os64_dom_handler_attributes(f.document) &
           (os64_dom_handler_bit("popstate") | os64_dom_handler_bit("message"))) == 0,
          "members: a div's window-only attribute has no mask bit");
    dom_script(&f,
        "document.getElementById('mask-win').remove();document.body.setAttribute('onpopstate','1');",
        "members: a window-only handler attribute on the body");
    check((os64_dom_handler_attributes(f.document) & os64_dom_handler_bit("popstate")) != 0,
          "members: the body's window-only attribute has its mask bit");
    dom_script(&f, "document.body.removeAttribute('onpopstate');", "members: the body's attribute removed");
    dom_script(&f, MEMBERS_ASSERT
        "function refused(g){try{g();}catch(e){return e instanceof TypeError;}return false;}"
        "var m=Object.getOwnPropertyDescriptor(HTMLMediaElement.prototype,'onencrypted'),"
        "v=Object.getOwnPropertyDescriptor(HTMLVideoElement.prototype,'onenterpictureinpicture');"
        "var a=document.createElement('audio'),vd=document.createElement('video'),dv=document.createElement('div');"
        "assert(m.get.call(a)===null&&m.get.call(vd)===null&&v.get.call(vd)===null,'their own receivers');"
        "assert(refused(function(){m.get.call(dv);})&&refused(function(){v.get.call(a);}),'a brand check each');"
        "window.L=[];vd.onenterpictureinpicture=function(){L.push(1);};vd.dispatchEvent(new Event('enterpictureinpicture'));"
        "vd.setAttribute('onleavepictureinpicture','L.push(2)');vd.dispatchEvent(new Event('leavepictureinpicture'));"
        "assert(L.join()==='1','a property, and no content attribute, as Chrome: '+L.join());",
        "members: the media elements' own handlers");
    dom_script(&f,
        "var w=document.body.appendChild(document.createElement('div'));w.id='mask-un';"
        "w.setAttribute('ondblclick','1');w.setAttribute('oncopy','1');",
        "members: uncounted handler attributes");
    check(os64_dom_handler_attributes(f.document) == 0, "members: an uncounted type's attribute has no mask bit");
    fixture_free(&f);
}

/* MathMLElement (MEMBERS.md § Slice 3's design state, 2): every element in
 * the MathML namespace, whatever its name; Illegal to construct; its own
 * names Chrome's but for the four its design names (slice 4a made focus
 * and blur its own). */
static void members_mathml_cases(void)
{
    char *capture = members_file("chrome159_handler_order.txt");
    if (capture == NULL) return;
    const char *own = strstr(capture, "MathMLElement.own\t");
    char *names = own != NULL ? strndup(own + strlen("MathMLElement.own\t"), strcspn(own, "\n") - strlen("MathMLElement.own\t"))
                              : NULL;
    free(capture);
    check(names != NULL, "members: the capture holds MathMLElement's own names");
    if (names == NULL) return;
    size_t cap = strlen(names) + 4096;
    char *source = malloc(cap);
    if (source == NULL) abort();
    snprintf(source, cap, MEMBERS_ASSERT
        "var theirs=new Set('%s'.split(',')),ours=Object.getOwnPropertyNames(MathMLElement.prototype),M='http://www.w3.org/1998/Math/MathML';"
        "assert(ours.filter(function(k){return !theirs.has(k);}).length===0,'none Chrome lacks: '+ours.filter(function(k){return !theirs.has(k);}));"
        "var lacking=Array.from(theirs).filter(function(k){return ours.indexOf(k)<0&&!/^on/.test(k);}).sort().join();"
        "assert(lacking==='attributeStyleMap,focusGroup,focusGroupStart,style','the four: '+lacking);"
        "assert(Object.getPrototypeOf(MathMLElement.prototype)===Element.prototype&&Object.getPrototypeOf(MathMLElement)===Element);"
        "assert(MathMLElement.prototype.constructor===MathMLElement&&MathMLElement.name==='MathMLElement');"
        "var r;try{new MathMLElement();}catch(e){r=e;}assert(r instanceof TypeError,'illegal to construct');"
        "['math','mi','semantics','annotation-xml','foo','MI'].forEach(function(n){var e=document.createElementNS(M,n);"
        "assert(e instanceof MathMLElement&&e.constructor===MathMLElement,n);});"
        "var h=document.createElement('div');h.innerHTML='<math><mi id=m>x</mi></math>';"
        "var m=h.querySelector('mi');assert(m.constructor===MathMLElement&&m.parentNode.constructor===MathMLElement,'parsed');"
        "assert(m.tabIndex===-1&&m.nonce===''&&m.autofocus===false&&typeof m.dataset==='object','HTMLOrSVGElement\\'s');"
        "m.dataset.fooBar='1';assert(m.getAttribute('data-foo-bar')==='1','dataset writes');"
        "m.autofocus=true;assert(m.hasAttribute('autofocus'),'autofocus reflects');"
        "m.tabIndex=3;assert(m.tabIndex===3&&m.getAttribute('tabindex')==='3','tabIndex reflects');"
        "assert(Object.prototype.toString.call(m)==='[object MathMLElement]');"
        "assert(!(document.createElementNS('urn:x','mi') instanceof MathMLElement)&&"
        "!(document.createElement('math') instanceof MathMLElement),'its namespace alone');",
        names);
    free(names);
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    if (fixture_ready(&f)) {
        dom_script(&f, source, "members: MathMLElement");
        fixture_free(&f);
    }
    free(source);
}
