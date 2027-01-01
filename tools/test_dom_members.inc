/* The members other browsers have (docs/design/pending/MEMBERS.md). */

#define MEMBERS_UA_CHROME "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) " \
                          "Chrome/159.0.0.0 Safari/537.36"

#define MEMBERS_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}" \
    "function throws(n,f){let caught=false;try{f()}catch(e){caught=true;" \
    "assert(e.name===n,'wanted '+n+' got '+e.name+': '+e.message)}assert(caught,'no '+n);}"

/* Document.prototype's location (slice 0): its getter and setter refuse a
 * receiver that is not a document, as the window's do, so a setter taken
 * off the prototype navigates nothing when called on another object. A
 * document of this binding still reads its window's Location and still
 * navigates by a set. */
static void members_location_receiver_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "var pair=Object.getOwnPropertyDescriptor(Document.prototype,'location');"
        "assert(pair&&pair.get&&pair.set,'Document.prototype has the accessor');"
        "throws('TypeError',()=>pair.set.call({},'http://fixture.test/elsewhere'));"
        "throws('TypeError',()=>pair.set.call(window,'http://fixture.test/elsewhere'));"
        "throws('TypeError',()=>pair.set.call(document.body,'http://fixture.test/elsewhere'));"
        "throws('TypeError',()=>pair.get.call({}));"
        "throws('TypeError',()=>pair.get.call(document.documentElement));"
        "assert(pair.get.call(document)===location,'a document reads its window\\'s Location');",
        "members: Document.prototype's location refuses another receiver");
    os64_dom_navigation_t ask;
    bool asked = os64_dom_take_navigation(f.binding, &ask);
    check(!asked, "members: a refused location set asks for no navigation");
    if (asked && ask.node != NULL) os64_html_release(f.document, ask.node);
    dom_script(&f, "document.location='http://fixture.test/next.html';", "members: document.location's set");
    asked = os64_dom_take_navigation(f.binding, &ask);
    check(asked && strcmp(ask.url, "http://fixture.test/next.html") == 0,
          "members: a document's location set still navigates");
    if (asked && ask.node != NULL) os64_html_release(f.document, ask.node);
    fixture_free(&f);
}

/* THE STYLE OBJECT (slice 1; MEMBERS.md § The style object): every name is
 * the declaration's own data property, read and written through the
 * declaration in any of its three spellings, and the prototype holds
 * CSSStyleDeclaration's members alone; the names yonder does not draw are
 * there under a Chrome agent alone and keep nothing. */
#define MEMBERS_STYLE_SHAPE \
    "var s=document.body.appendChild(document.createElement('p')).style,P=CSSStyleDeclaration.prototype,d=Object.getOwnPropertyDescriptor;" \
    "assert(!P.hasOwnProperty('color')&&!P.hasOwnProperty('backgroundColor')&&!P.hasOwnProperty('background-color')," \
    "'the prototype holds no name');" \
    "assert(typeof d(P,'cssFloat').get==='function'&&typeof d(P,'cssText').get==='function','its members');" \
    "var c=d(s,'color');" \
    "assert(c&&c.value===''&&c.writable&&c.enumerable&&c.configurable&&!c.get&&!c.set,'a name is own data');" \
    "s.color='red';assert(d(s,'color').value==='red'&&s.getPropertyValue('color')==='red','a set writes');" \
    "s['background-color']='blue';assert(s.backgroundColor==='blue'&&d(s,'background-color').value==='blue','dashed');" \
    "s.WebkitTextFillColor='green';assert(s.webkitTextFillColor==='green'&&s['-webkit-text-fill-color']==='green','webkit');" \
    "assert(s.float===s.cssFloat&&'float' in s,'float');" \
    "s.color=null;assert(s.color===''&&s.cssText.indexOf('color: red')<0,'null empties a name');" \
    "assert(s.length===2&&s[0]==='background-color'&&d(s,'0').value==='background-color'&&!d(s,'0').writable);" \
    "var k=Object.keys(s);assert(k[0]==='0'&&k[1]==='1'&&k[2]!=='2','the indices, then the names');" \
    "var n=Object.getOwnPropertyNames(s).slice(2);assert(n.join()===n.slice().sort().join(),'by spelling');" \
    "assert(n.indexOf('float')>=0&&n.indexOf('cssFloat')<0&&n.indexOf('background-color')<0&&n.indexOf('WebkitTextFillColor')<0," \
    "'one spelling each');" \
    "assert(new Set(n).size===n.length,'no name twice');" \
    "assert(!('Color' in s)&&!('backgroundcolor' in s)&&!('-Webkit-text-fill-color' in s)&&!('bogusName' in s),'not a name');" \
    "s.bogusName=1;assert(s.bogusName===1&&s.hasOwnProperty('bogusName'),'anything else is ordinary');" \
    "throws('TypeError',()=>{'use strict';s[0]='x'});s[0]='x';assert(s[0]==='background-color','an index refuses');" \
    "Object.defineProperty(s,'color',{value:'teal'});" \
    "assert(s.color==='teal'&&s.getPropertyValue('color')==='teal'&&!s.hasOwnProperty('teal'),'defineProperty with a value sets');" \
    "Object.defineProperty(s,'color',{get(){return 'mine'},configurable:true});assert(s.color==='mine','an accessor over it');" \
    "var o=Object.create(s);o.margin='1px';assert(o.hasOwnProperty('margin')&&s.margin==='','a set through another receiver');" \
    "s.cssText='';"

static void members_style_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT MEMBERS_STYLE_SHAPE
        "assert(!('accentColor' in s)&&!('accent-color' in s)&&d(s,'accentColor')===undefined,'undrawn: not under yonder\\'s agent');"
        "s.accentColor='red';assert(s.accentColor==='red'&&s.hasOwnProperty('accentColor')&&s.cssText==='','an ordinary property');"
        "delete s.accentColor;",
        "members: the style object under yonder's agent");
    chrome_agent = MEMBERS_UA_CHROME;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, MEMBERS_ASSERT MEMBERS_STYLE_SHAPE
        "assert('accentColor' in s&&'accent-color' in s&&'webkitAppRegion' in s&&'-webkit-app-region' in s,'undrawn: there');"
        "var a=d(s,'accentColor');assert(a&&a.value===''&&a.writable&&a.enumerable&&a.configurable,'undrawn: own data');"
        "s.accentColor='red';s['accent-color']='red';assert(s.accentColor===''&&s.cssText===''&&s.length===0,'undrawn: keeps nothing');"
        "s.setProperty('accent-color','red');assert(s.getPropertyValue('accent-color')==='','nor through setProperty');"
        "assert(Object.keys(s).indexOf('accentColor')>=0,'undrawn: listed');"
        "assert(!CSS.supports('accent-color','red')&&!CSS.supports('accent-color: red'),'undrawn: not supported');"
        "var st=document.createElement('style');st.textContent='p{accent-color:red;color:red}';document.head.appendChild(st);"
        "var rs=st.sheet.cssRules[0].style;assert(rs.color==='red'&&'accentColor' in rs&&rs.accentColor===''&&"
        "rs.cssText.indexOf('accent')<0,'undrawn: a rule\\'s style, and the sheet keeps no trace: '+rs.cssText);"
        "rs.accentColor='blue';assert(rs.accentColor===''&&rs.cssText.indexOf('accent')<0);st.remove();",
        "members: the style object under Chrome's agent");
    /* A name's set is [CEReactions] (CSSOM), as the accessor it replaced
     * was: the element's attributeChangedCallback runs before it returns. */
    custom_script(&f, MEMBERS_ASSERT
        "window.L=[];class MR extends HTMLElement{static get observedAttributes(){return['style']}"
        "attributeChangedCallback(n,o,v){L.push(n+'='+v)}};customElements.define('x-members',MR);"
        "var r=document.createElement('x-members');document.body.appendChild(r);"
        "r.style.color='red';assert(L.length===1&&/^style=/.test(L[0]),'a name\\'s set runs its reactions: '+L);"
        "L=[];r.style['background-color']='blue';assert(L.length===1,'dashed too: '+L);r.remove();",
        "members: a name's set runs the element's reactions");
    /* Every name drawn keeps a value and every name undrawn keeps none,
     * its own or another name's, so no name is in both tables; the drawn
     * ones are every agent's. */
    static const char kBoth[] =
        "function kept(){var s=document.createElement('div').style,out={kept:[],not:[],wrote:[]};"
        "for(var n of Object.getOwnPropertyNames(s)){if(/^[0-9]+$/.test(n))continue;s.cssText='';s[n]='inherit';"
        "if(s[n]==='inherit')out.kept.push(n);else{out.not.push(n);if(s.cssText!=='')out.wrote.push(n);}}return out;}";
    char source[4096];
    snprintf(source, sizeof(source), MEMBERS_ASSERT "%s"
        "var r=kept();globalThis.membersChrome=r;"
        "assert(r.not.length>300&&r.not.indexOf('accentColor')>=0&&r.not.indexOf('color')<0,'chrome: '+r.not.length);"
        "assert(r.wrote.length===0,'an undrawn name writes under no other name: '+r.wrote.slice(0,5).join());",
        kBoth);
    dom_script(&f, source, "members: the in-both test under Chrome's agent");
    chrome_agent = NULL;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    snprintf(source, sizeof(source), MEMBERS_ASSERT "%s"
        "var r=kept(),c=globalThis.membersChrome;"
        "assert(r.not.length===0,'yonder: every name keeps: '+r.not.slice(0,5).join());"
        "assert(r.kept.join()===c.kept.join(),'the drawn names are the same under both agents');"
        "assert(!('accentColor' in document.body.style),'the agent changed back takes the undrawn away');",
        kBoth);
    dom_script(&f, source, "members: the in-both test under yonder's agent");
    fixture_free(&f);
    /* A name the Modern Web arc added goes with its switch, from the
     * names and the listing alike. */
    f = view_fixture(false, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT "var s=document.body.style;"
        "assert(!('aspectRatio' in s)&&!('aspect-ratio' in s)&&Object.keys(s).indexOf('aspectRatio')<0&&'color' in s,"
        "'a marked name is not there with the switch off');",
        "members: the style object with the Modern Web switch off");
    fixture_free(&f);
}

/* The computed declaration shares the style object's shape: its names own
 * data that refuse every change, its indices read-only, the undrawn names
 * reading "" under a Chrome agent alone. */
static void members_computed_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    ComputedFake c = {.document = f.document};
    os64_dom_set_computed(f.binding, fake_computed, &c);
    static const char kShape[] =
        "var cs=getComputedStyle(document.body),d=Object.getOwnPropertyDescriptor;"
        "assert(Object.getPrototypeOf(cs)===CSSStyleDeclaration.prototype,'one prototype');"
        "var c=d(cs,'color');assert(c.value==='rgb(1, 2, 3)'&&c.writable&&c.enumerable&&c.configurable,'own data');"
        "var i=d(cs,'0');assert(i&&!i.writable&&i.enumerable&&i.configurable&&i.value===cs.item(0),'an index');"
        "throws('NoModificationAllowedError',()=>{cs.color='red'});"
        "throws('NoModificationAllowedError',()=>{cs['background-color']='red'});"
        "throws('NoModificationAllowedError',()=>Object.defineProperty(cs,'color',{value:'red'}));"
        "throws('TypeError',()=>{'use strict';cs[0]='x'});"
        "var k=Object.keys(cs);assert(k[0]==='0'&&k[cs.length]!==String(cs.length)&&k.indexOf('color')>=0,'indices, then names');"
        "cs.bogusName=1;assert(cs.bogusName===1,'anything else is ordinary');";
    char source[4096];
    snprintf(source, sizeof(source), MEMBERS_ASSERT "%s"
        "assert(!('accentColor' in cs)&&cs.accentColor===undefined,'undrawn: not under yonder\\'s agent');", kShape);
    dom_script(&f, source, "members: the computed declaration under yonder's agent");
    chrome_agent = MEMBERS_UA_CHROME;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    snprintf(source, sizeof(source), MEMBERS_ASSERT "%s"
        "var a=d(cs,'accentColor');assert(a&&a.value===''&&a.writable,'undrawn: reads empty');"
        "throws('NoModificationAllowedError',()=>{cs.accentColor='red'});"
        "assert(k.indexOf('accentColor')>=0,'undrawn: listed');", kShape);
    dom_script(&f, source, "members: the computed declaration under Chrome's agent");
    chrome_agent = NULL;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    fixture_free(&f);
}

/* DEFINES AND INTEGRITY, as Chrome 159 answers them (the kit's cold-read
 * capture), on an element's style (`s`) and a computed declaration (`cs`):
 * an accessor over a name is an ordinary property listed once until it is
 * deleted; any other define on a name sets a value given (s) or is refused
 * unless it asks nothing (cs), and changes no attribute; preventExtensions,
 * seal and freeze are refused. Where an expando and a symbol sit against
 * the indices is the engine's order (DEBTS.md's row "A style object's
 * expandos list ahead of its indices"). */
#define MEMBERS_DEFINES \
    "function count(o,n){var g=Object.getOwnPropertyNames(o).filter(k=>k===n).length," \
    "k=Object.keys(o).filter(k=>k===n).length,f=0;for(var i in o)if(i===n)f++;" \
    "var r=Reflect.ownKeys(o).filter(k=>k===n).length;return g+','+k+','+f+','+r;}" \
    "function same(o,n,v){var c=Object.getOwnPropertyDescriptor(o,n);" \
    "return c&&c.value===v&&c.writable&&c.enumerable&&c.configurable&&!c.get;}" \
    "function sealing(o,why){for(var verb of ['seal','freeze','preventExtensions'])" \
    "throws('TypeError',()=>Object[verb](o));" \
    "assert(Reflect.preventExtensions(o)===false,why+': Reflect refuses');" \
    "assert(Object.isExtensible(o)&&!Object.isSealed(o)&&!Object.isFrozen(o),why+': still extensible');" \
    "o.zz=1;assert(o.zz===1,why+': an expando after');delete o.zz;}"

static void members_style_define_cases(void)
{
    DomFixture f = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&f)) return;
    ComputedFake c = {.document = f.document};
    os64_dom_set_computed(f.binding, fake_computed, &c);
    dom_script(&f, MEMBERS_ASSERT MEMBERS_DEFINES
        "function fresh(){var e=document.body.appendChild(document.createElement('p'));e.style.color='red';return e.style}"
        "var s=fresh();"
        "Object.defineProperty(s,'color',{get(){return 'x'},configurable:true});"
        "assert(s.color==='x'&&count(s,'color')==='1,1,1,1','an accessor is listed once: '+count(s,'color'));"
        "assert(delete s.color&&same(s,'color','red')&&count(s,'color')==='1,1,1,1','deleted, the name again');"
        "for(var ask of [{configurable:false},{enumerable:false},{writable:false},{}]){s=fresh();"
        "assert(Reflect.defineProperty(s,'color',ask)===true,'succeeds: '+JSON.stringify(ask));"
        "assert(same(s,'color','red')&&count(s,'color')==='1,1,1,1','applies nothing: '+JSON.stringify(ask));}"
        "s=fresh();Object.defineProperty(s,'color',{value:'green',configurable:false,writable:false});"
        "assert(same(s,'color','green'),'a value is set, the attributes kept');"
        "sealing(fresh(),'s');assert(same(s,'color','green'),'a refused seal changes no name');"
        "s=fresh();s.foo=1;s[Symbol.for('x')]=1;var keys=Reflect.ownKeys(s);"
        "assert(keys[0]==='foo'&&keys[1]===Symbol.for('x')&&keys[2]==='0'&&keys[3]!=='foo','the engine\\'s order: '+"
        "keys.slice(0,4).map(String).join());"
        "var cs=getComputedStyle(document.body);"
        "Object.defineProperty(cs,'color',{get(){return 'x'},configurable:true});"
        "assert(cs.color==='x'&&count(cs,'color')==='1,1,1,1','computed: an accessor is listed once: '+count(cs,'color'));"
        "assert(delete cs.color&&same(cs,'color','rgb(1, 2, 3)'),'computed: deleted, the name again');"
        "for(var ask of [{configurable:false},{enumerable:false},{writable:false},{value:'red'}]){"
        "throws('NoModificationAllowedError',()=>Object.defineProperty(cs,'color',ask));"
        "throws('NoModificationAllowedError',()=>Reflect.defineProperty(cs,'color',ask));"
        "assert(same(cs,'color','rgb(1, 2, 3)'),'computed: nothing applied');}"
        "assert(Reflect.defineProperty(cs,'color',{})===true,'computed: asking nothing succeeds');"
        "sealing(getComputedStyle(document.body),'cs');"
        "window.shadowed=fresh();Object.defineProperty(shadowed,'accentColor',{get(){return 2},configurable:true,enumerable:true});"
        "assert(count(shadowed,'accentColor')==='1,1,1,1','an undrawn spelling is ordinary here');",
        "members: defines and integrity on the style objects");
    /* An undrawn name keeps nothing, an empty value no more than another:
     * the element gains no style attribute. An accessor a page put over a
     * spelling before the agent made it a name is still listed once. */
    chrome_agent = MEMBERS_UA_CHROME;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, MEMBERS_ASSERT MEMBERS_DEFINES
        "var e=document.createElement('div');e.style.accentColor='';"
        "assert(!e.hasAttribute('style'),'an empty undrawn value writes no attribute');"
        "e.style.accentColor=null;assert(!e.hasAttribute('style')&&e.style.cssText==='','nor does null');"
        "Object.defineProperty(e.style,'accentColor',{get(){return 1},configurable:true});"
        "assert(count(e.style,'accentColor')==='1,1,1,1','an undrawn name shadowed is listed once');"
        "assert(shadowed.accentColor===2&&count(shadowed,'accentColor')==='1,1,1,1',"
        "'shadowed before the agent made it a name, still listed once');",
        "members: an empty undrawn value under Chrome's agent");
    chrome_agent = NULL;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    fixture_free(&f);
}

/* A computed declaration a page keeps from a frame that has departed:
 * whatever its prototype and its ordinary keys answer still answers, and
 * a name, which asks the departed binding, does as it did before. */
static void members_computed_departed_cases(void)
{
    ChildInstallFixture f;
    int policy = OS64_JS_TEARDOWN_FATAL;
    if (!child_install_open(&f, policy, true)) {
        child_install_close(&f, policy);
        return;
    }
    os64_dom_child_t child = chrome_frame_made(&f);
    ComputedFake c = {0};
    if (child.state == OS64_DOM_CHILD_ACTIVE) {
        os64_dom_set_computed(child.binding, fake_computed, &c);
        os64_js_outcome_t out;
        JSContext *top = os64_js_realm_context(f.parent, OS64_JS_ABI_ID, &out);
        JSContext *framed = os64_js_realm_context(child.realm, OS64_JS_ABI_ID, &out);
        JSValue global = JS_GetGlobalObject(top);
        check(JS_SetPropertyStr(top, global, "kid", JS_GetGlobalObject(framed)) >= 0,
              "members: the frame's window handed to the top one");
        JS_FreeValue(top, global);
        realm_script(f.parent, "var keptCs=kid.getComputedStyle(kid.document.body);keptCs.mine=7;"
            "var before=(function(){try{return typeof keptCs.color}catch(e){return 'throws '+e.name}})();delete window.kid;",
            "members: the top window keeps the frame's computed declaration");
        check(os64_dom_depart(child.binding, &out) == OS64_JS_OK &&
              os64_dom_depart_finish(child.binding, &out) == OS64_JS_OK, "members: the frame departs");
        realm_script(f.parent, MEMBERS_ASSERT
            "function got(f){try{return f()}catch(e){return 'throws '+e.name}}"
            "assert(typeof got(()=>keptCs.constructor)==='function','constructor');"
            "assert(got(()=>String(keptCs))==='[object CSSStyleDeclaration]','String(): '+got(()=>String(keptCs)));"
            "assert(got(()=>keptCs.mine)===7&&got(()=>keptCs.then)===undefined,'an expando and a then probe');"
            "var now=got(()=>typeof keptCs.color);"
            /* The departed window has no style provider and is retired: its
             * door answers the row, "" (libdom view.c no_style). */
            "assert(before==='string'&&now==='string'&&got(()=>keptCs.color)==='','a name asks the binding: '+before+' / '+now);",
            "members: a departed frame's computed declaration");
    }
    child_install_close(&f, policy);
}

/* A frame takes its top window's agent (CHROME_LIKE.md § 4), and with it
 * the undrawn names; a style object answers by its own binding's agent. */
static void members_style_frame_cases(void)
{
    ChildInstallFixture f;
    int policy = OS64_JS_TEARDOWN_FATAL;
    if (!child_install_open(&f, policy, true)) {
        child_install_close(&f, policy);
        return;
    }
    chrome_agent = MEMBERS_UA_CHROME;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    os64_dom_child_t child = chrome_frame_made(&f);
    if (child.state == OS64_DOM_CHILD_ACTIVE) {
        realm_script(child.realm, MEMBERS_ASSERT
            "var s=document.createElement('div').style;"
            "assert('accentColor' in s&&s.accentColor===''&&'color' in s,'a frame under Chrome\\'s agent');",
            "members: a frame's style object under Chrome's agent");
        chrome_agent = NULL;
        os64_dom_set_user_agent(child.binding, chrome_agent_of, NULL);
        realm_script(child.realm, MEMBERS_ASSERT
            "assert(!('accentColor' in document.createElement('div').style),'its own agent changed');",
            "members: a frame's style object under yonder's agent");
    }
    chrome_agent = NULL;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    child_install_close(&f, policy);
}

/* A frame's realm has the table's members as the page's has (MEMBERS.md
 * § How the installer walks it), and a member taken off the top window's
 * prototype answers for the frame's element, of the same cluster, by the
 * interface it implements. */
static void members_table_frame_cases(void)
{
    ChildInstallFixture f;
    int policy = OS64_JS_TEARDOWN_FATAL;
    if (!child_install_open(&f, policy, true)) {
        child_install_close(&f, policy);
        return;
    }
    os64_dom_child_t child = chrome_frame_made(&f);
    if (child.state == OS64_DOM_CHILD_ACTIVE) {
        realm_script(child.realm, MEMBERS_ASSERT
            "var i=document.createElement('img');assert(i.decoding==='auto'&&i.border==='','img in a frame');"
            "i.decoding='sync';assert(i.getAttribute('decoding')==='sync','a set in a frame');"
            "var d=document.createElement('div');assert(d.ariaLabel===null&&d.role===null&&d.translate===true,'Element');"
            "var s=document.createElement('script');assert(s.async===true,'force async in a frame');"
            "d.ariaActiveDescendantElement=i;document.body.append(d,i);assert(d.ariaActiveDescendantElement===i,'aria');",
            "members: the table's members in a frame");
        os64_js_outcome_t out;
        JSContext *top = os64_js_realm_context(f.parent, OS64_JS_ABI_ID, &out);
        JSContext *framed = os64_js_realm_context(child.realm, OS64_JS_ABI_ID, &out);
        JSValue global = JS_GetGlobalObject(top);
        check(JS_SetPropertyStr(top, global, "kid", JS_GetGlobalObject(framed)) >= 0,
              "members: the frame's window handed to the top one");
        JS_FreeValue(top, global);
        realm_script(f.parent, MEMBERS_ASSERT
            "function threw(f){try{f();return false}catch(e){return e instanceof TypeError}}"
            "var get=Object.getOwnPropertyDescriptor(HTMLImageElement.prototype,'decoding').get;"
            "assert(get.call(kid.document.createElement('img'))==='auto','the top\\'s getter on the frame\\'s img');"
            "assert(threw(()=>get.call(kid.document.createElement('div'))),'and not on its div');"
            "var p=document.adoptNode(kid.document.createElement('p'));p.setAttribute('nonce','');p.nonce='n';"
            "assert(p.cloneNode().nonce==='n','a clone carries the slot of an element made in the frame and adopted');"
            "delete window.kid;",
            "members: a member across the frame's realm");
    }
    child_install_close(&f, policy);
}

/* HOW A NAME LEAVES THE UNDRAWN LIST (MEMBERS.md § How a name leaves the
 * list): the table holds no name twice (kept in strcmp's order, a twin is
 * its neighbour), libgarb knows none of its names under either switch, the
 * transition names are in neither it nor libgarb's alias rows, and the
 * aliases and flow-relative names group D became are known. */
#include "../userland/libdom/style_undrawn.h"
#include <garb/values.h>

static void members_undrawn_table_cases(void)
{
    size_t count = sizeof(kUndrawn) / sizeof(kUndrawn[0]);
    unsigned unsorted = 0, known = 0;
    for (size_t i = 0; i < count; i++) {
        if (i != 0 && strcmp(kUndrawn[i-1], kUndrawn[i]) >= 0) {
            fprintf(stderr, "members: the undrawn table is out of order at %s\n", kUndrawn[i]);
            unsorted++;
        }
        if (garb_prop_known(kUndrawn[i], strlen(kUndrawn[i]), false) ||
            garb_prop_known(kUndrawn[i], strlen(kUndrawn[i]), true)) {
            fprintf(stderr, "members: libgarb knows %s, which is in the undrawn table\n", kUndrawn[i]);
            known++;
        }
        check(strstr(kUndrawn[i], "transition") == NULL || strstr(kUndrawn[i], "view-transition") != NULL,
              "members: no transition name is undrawn");
    }
    check(count == 379, "members: the undrawn table holds what MEMBERS_STYLE.tsv decided, less the "
                        "names libgarb has learned since");
    check(unsorted == 0, "members: the undrawn table is in strcmp's order, each name once");
    check(known == 0, "members: libgarb knows no undrawn name");
    static const char *const font_controls[] = {
        "font-variant-caps", "font-variant-ligatures", "font-feature-settings", "-webkit-font-feature-settings",
        "font-variation-settings"};
    for (size_t i = 0; i < sizeof(font_controls) / sizeof(font_controls[0]); i++)
        check(garb_prop_known(font_controls[i], strlen(font_controls[i]), false),
              "members: the font controls removed from the undrawn table reach libgarb");
    static const char *const kGroupD[] = {
        "grid-column-gap", "grid-row-gap", "-webkit-column-gap", "-webkit-opacity", "-webkit-margin-start",
        "-webkit-border-after-color", "-webkit-logical-width", "-webkit-max-logical-height",
        "border-start-start-radius", "border-end-end-radius", "overflow-block", "overflow-inline"};
    for (size_t i = 0; i < sizeof(kGroupD) / sizeof(kGroupD[0]); i++) {
        bool is = garb_prop_known(kGroupD[i], strlen(kGroupD[i]), false);
        if (!is) fprintf(stderr, "members: libgarb does not know %s\n", kGroupD[i]);
        check(is, "members: group D's aliases and flow-relative names are known");
    }
}

/* A group D alias is a name of every agent's: set through it, it reads
 * back through it, and CSS.supports answers for it as for its twin. Read
 * back through the twin it is not yet (DEBTS.md: an inline style keeps its
 * text as written), so neither is checked here. */
static void members_alias_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT "var s=document.createElement('p').style;"
        "[['gridColumnGap','grid-column-gap','4px'],['webkitColumnGap','-webkit-column-gap','5px'],"
        "['webkitOpacity','-webkit-opacity','0.5'],['webkitMarginStart','-webkit-margin-start','6px'],"
        "['webkitBorderAfterColor','-webkit-border-after-color','red'],['webkitLogicalWidth','-webkit-logical-width','7px'],"
        "['borderStartStartRadius','border-start-start-radius','8px'],['overflowBlock','overflow-block','hidden'],"
        "['overflowInline','overflow-inline','hidden']].forEach(function(t){"
        "assert(t[0] in s&&t[1] in s,t[0]+' is a name');s.cssText='';s[t[0]]=t[2];"
        "assert(s[t[0]]===t[2]&&s[t[1]]===t[2],t[0]+' reads back: '+s[t[0]]);"
        "assert(CSS.supports(t[1],t[2]),t[1]+' is supported');});",
        "members: group D's aliases and flow-relative names");
    dom_script(&f, MEMBERS_ASSERT "var s=document.createElement('p').style;"
        "assert('fontVariationSettings' in s,'axis property');"
        "s.fontVariationSettings=\"'wght' 100, 'wdth' 200, 'wght' 300, 'FILL' 1, 'wdth' 400\";"
        "assert(s.fontVariationSettings==='\"wght\" 100, \"wdth\" 200, \"wght\" 300, \"FILL\" 1, \"wdth\" 400',s.fontVariationSettings);"
        "var a=Array(32).fill('\"FILL\" 1').join(',');"
        "assert(CSS.supports('font-variation-settings',a)&&!CSS.supports('font-variation-settings',a+',\"FILL\" 2'),'list cap');"
        "s.font='16px serif';assert(s.fontVariationSettings==='normal',s.fontVariationSettings);"
        "assert(CSS.supports('font-tech(variations)')&&CSS.supports('font-format(woff2)')&&"
        "!CSS.supports('font-format(\"woff2\")')&&!CSS.supports('font-format(woff2-variations)'),'hints');",
        "members: specified axis order and font shorthand reset");
    fixture_free(&f);
}

/* A SET WHOSE RECEIVER IS ANOTHER OBJECT, as Chrome 159 answers it (the
 * kit's setrecv capture), on an element's style and a computed declaration,
 * each through Reflect.set with a plain receiver and with Object.create of
 * the declaration, and by assignment through the latter. A present index
 * stands as writable data would, whatever the prototype chain holds, so
 * the value lands on the receiver by ECMAScript's rules for one: refused
 * by a primitive, an accessor, a read-only property or another
 * declaration's present index. A name goes the prototype's way, landing
 * on the receiver when the chain holds nothing of it and never writing the
 * declaration; another declaration as the receiver writes its own name
 * (an element's style) or throws (a computed one). An index past the
 * other declaration's length is refused there, as a define of it is;
 * Chrome alone keeps that one as the other declaration's own property
 * (the kit's absidx capture) while refusing the same define made
 * directly, which an engine whose set ends in the define cannot tell
 * apart. A declaration a page gave a null prototype hands every key to the
 * receiver by the same rules (the kit's nullproto capture). What Chrome
 * answers when the chain holds a name the declaration also answers to is
 * not this:
 * the chain's property hides the name (DEBTS.md's row "A name on a style
 * object's prototype chain"). */
#define MEMBERS_SET_RECEIVER \
    "var D=Object.getOwnPropertyDescriptor,bad=[],names=['color','accentColor','background-color'];" \
    "function desc(o,k){var c=D(o,k);return !c?'none':c.get||c.set?'accessor':" \
    "c.value+':'+(c.writable?'w':'')+(c.enumerable?'e':'')+(c.configurable?'c':'');}" \
    "function t(f){try{return String(f())}catch(e){return e.name}}" \
    "function same(k,row,got,want){if(got!==want)bad.push(k+' '+row+': got '+got+', want '+want);}" \
    "['0','999','color','accentColor','background-color','zz'].forEach(function(k){" \
    "var P=k==='0',N=names.indexOf(k)>=0,o,r,g;" \
    "o=make();r={};same(k,'plain',t(()=>Reflect.set(o,k,'blue',r))+' '+desc(r,k),'true blue:wec');" \
    "if(!computed&&N)same(k,'the declaration kept',o[k],k==='color'?'red':'');" \
    "o=make();r=Object.create(o);same(k,'created',t(()=>Reflect.set(o,k,'blue',r))+' '+desc(r,k),'true blue:wec');" \
    "o=make();r=Object.create(o);r[k]='blue';same(k,'assigned',desc(r,k),'blue:wec');" \
    "o=make();r=Object.create(o);same(k,'assigned strict',t(()=>{'use strict';r[k]='blue';})+' '+desc(r,k),'undefined blue:wec');" \
    "o=make();r=Object.defineProperty({},k,{value:'x',writable:true,configurable:true});" \
    "same(k,'over writable',t(()=>Reflect.set(o,k,'blue',r))+' '+desc(r,k),'true blue:wc');" \
    "o=make();r=Object.defineProperty({},k,{value:'x',configurable:true});" \
    "same(k,'over read-only',t(()=>Reflect.set(o,k,'blue',r))+' '+desc(r,k),'false x:c');" \
    "o=make();g='none';r=Object.defineProperty({},k,{set(v){g=v},configurable:true});" \
    "same(k,'over a setter',t(()=>Reflect.set(o,k,'blue',r))+' '+g,'false none');" \
    "o=make();same(k,'primitive',t(()=>Reflect.set(o,k,'blue',5)),'false');" \
    "o=make();var o2=other();same(k,'another declaration',t(()=>Reflect.set(o,k,'blue',o2))," \
    "P||k==='999'?'false':N&&computed?'NoModificationAllowedError':'true');" \
    "if(!computed&&k==='color')same(k,'another declaration written',o2.color+' '+o.color,'blue red');" \
    "[CSSStyleDeclaration.prototype,Object.prototype].forEach(function(h,i){var w=i?' on Object.prototype':' on the prototype';" \
    "o=make();r={};g='none';Object.defineProperty(h,k,{set(v){g=v},get(){return 'p'},configurable:true});" \
    "var got=t(()=>Reflect.set(o,k,'blue',r))+' '+g+' '+desc(r,k);delete h[k];" \
    "same(k,'a setter'+w,got,P?'true none blue:wec':'true blue none');" \
    "o=make();r={};Object.defineProperty(h,k,{value:'p',configurable:true});" \
    "got=t(()=>Reflect.set(o,k,'blue',r))+' '+desc(r,k);delete h[k];" \
    "same(k,'read-only'+w,got,P?'true blue:wec':'false none');});" \
    "function bare(){var x=make();Object.setPrototypeOf(x,null);return x;}" \
    "r=Object.defineProperty({},k,{value:1,configurable:true});" \
    "same(k,'no prototype, over read-only',t(()=>Reflect.set(bare(),k,2,r))+' '+desc(r,k),'false 1:c');" \
    "r=Object.defineProperty({},k,{value:1,writable:true});" \
    "same(k,'no prototype, over writable unconfigurable',t(()=>Reflect.set(bare(),k,2,r))+' '+desc(r,k),'true 2:w');" \
    "g='none';r=Object.defineProperty({},k,{set(v){g=v},configurable:true});" \
    "same(k,'no prototype, over a setter',t(()=>Reflect.set(bare(),k,2,r))+' '+g,'false none');" \
    "r={};same(k,'no prototype, plain',t(()=>Reflect.set(bare(),k,2,r))+' '+desc(r,k),'true 2:wec');" \
    "same(k,'no prototype, primitive',t(()=>Reflect.set(bare(),k,2,5)),'false');" \
    "r=Object.preventExtensions({});same(k,'no prototype, not extensible',t(()=>Reflect.set(bare(),k,2,r))+' '+desc(r,k),'false none');" \
    "r=Object.create(bare());same(k,'no prototype, assigned strict',t(()=>{'use strict';r[k]=2;})+' '+desc(r,k),'undefined 2:wec');});" \
    "o=make();g='none';Object.defineProperty(o,'color',{get(){return 'g'},set(v){g=v},configurable:true});r={};" \
    "same('color','under a page\\'s accessor',t(()=>Reflect.set(o,'color','blue',r))+' '+g+' '+desc(r,'color'),'true blue none');" \
    "assert(bad.length===0,bad.join('; '));"

static void members_set_receiver_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (fixture_ready(&f)) {
        chrome_agent = MEMBERS_UA_CHROME;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        dom_script(&f, MEMBERS_ASSERT "var computed=false;"
            "function make(){var e=document.body.appendChild(document.createElement('div'));e.style.color='red';return e.style;}"
            "var other=make;" MEMBERS_SET_RECEIVER,
            "members: a set through another receiver, an element's style");
        chrome_agent = NULL;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        fixture_free(&f);
    }
    DomFixture v = view_fixture(true, "http://view.test/page.html");
    if (!fixture_ready(&v)) return;
    ComputedFake c = {.document = v.document};
    os64_dom_set_computed(v.binding, fake_computed, &c);
    chrome_agent = MEMBERS_UA_CHROME;
    os64_dom_set_user_agent(v.binding, chrome_agent_of, NULL);
    dom_script(&v, MEMBERS_ASSERT "var computed=true;"
        "function make(){return getComputedStyle(document.body);}"
        "function other(){return getComputedStyle(document.documentElement);}"
        "assert(make()!==other()&&make().length>0,'two declarations, not empty');" MEMBERS_SET_RECEIVER,
        "members: a set through another receiver, a computed declaration");
    chrome_agent = NULL;
    os64_dom_set_user_agent(v.binding, chrome_agent_of, NULL);
    fixture_free(&v);
}

/* THE MEMBERS WITH STEPS OF THEIR OWN (slice 2; MEMBERS.md § R), beyond
 * what the reflections probe reads on a lone element: a brand check by the
 * interface a row is on; what translate, spellcheck, writingSuggestions,
 * autocapitalize and autocorrect read from an ancestor or the form owner;
 * the nonce slot, which no attribute shows, which an attribute set or
 * removal restores and a clone carries; a script's FORCE ASYNC, set on one
 * a script makes and cleared when its async attribute is set or removed;
 * neither moved by a removal of an attribute the element lacks (Chrome
 * 159, the kit's removenone capture); Document's colours over the body;
 * part's one list; and the aria element reflections by the tree's rules. */
static void members_steps_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "var g=Object.getOwnPropertyDescriptor(HTMLImageElement.prototype,'alt').get;"
        "throws('TypeError',()=>g.call(document.createElement('div')));"
        "throws('TypeError',()=>g.call({}));"
        "assert(g.call(Object.assign(document.createElement('img'),{alt:'a'}))==='a','on its own kind');"
        "var a=Object.getOwnPropertyDescriptor(SVGAElement.prototype,'rel').get,S='http://www.w3.org/2000/svg';"
        "throws('TypeError',()=>a.call(document.createElementNS(S,'g')));"
        "assert(a.call(document.createElementNS(S,'a'))==='','an SVG a');"
        "var m=Object.getOwnPropertyDescriptor(HTMLMediaElement.prototype,'disableRemotePlayback').get;"
        "assert(m.call(document.createElement('audio'))===false,'an audio is a media element');"
        "throws('TypeError',()=>m.call(document.createElement('img')));",
        "members: a member's brand is its interface");
    dom_script(&f, MEMBERS_ASSERT
        "var o=document.createElement('div'),i=o.appendChild(document.createElement('span'));"
        "o.setAttribute('translate','no');assert(!i.translate,'translate inherits');"
        "i.setAttribute('translate','bogus');assert(!i.translate,'an invalid value inherits');"
        "i.translate=true;assert(i.getAttribute('translate')==='yes'&&i.translate);"
        "o.setAttribute('spellcheck','false');assert(!i.spellcheck,'spellcheck inherits');"
        "o.setAttribute('writingsuggestions','false');assert(i.writingSuggestions==='false','writingSuggestions inherits');"
        "var form=document.body.appendChild(document.createElement('form'));"
        "form.setAttribute('autocapitalize','words');form.setAttribute('autocorrect','off');"
        "var t=form.appendChild(document.createElement('textarea')),d=form.appendChild(document.createElement('div'));"
        "assert(t.autocapitalize==='words'&&d.autocapitalize==='','a form control takes its form\\'s hint');"
        "assert(t.autocorrect===false&&d.autocorrect===true,'and its autocorrection');"
        "var u=form.appendChild(document.createElement('input'));u.type='url';u.autocorrect=true;"
        "assert(u.autocorrect===false&&u.getAttribute('autocorrect')==='on','a URL field never corrects');"
        "var x=document.createElement('a');assert(!x.draggable);x.href='#';assert(x.draggable,'a link is draggable');"
        "assert(document.createElement('img').draggable,'an image is');form.remove();",
        "members: the members that read an ancestor or the form owner");
    dom_script(&f, MEMBERS_ASSERT
        "var e=document.createElement('div');e.setAttribute('nonce','abc');assert(e.nonce==='abc');"
        "e.nonce='xyz';assert(e.nonce==='xyz'&&e.getAttribute('nonce')==='abc','the slot shows no attribute');"
        "var c=e.cloneNode(true);assert(c.nonce==='xyz','a clone carries the slot');"
        "var deep=document.createElement('p');deep.appendChild(e);assert(deep.cloneNode(true).firstChild.nonce==='xyz','deep');"
        "e.setAttribute('nonce','new');assert(e.nonce==='new','an attribute change restores it');"
        "e.removeAttribute('nonce');assert(e.nonce==='','and its removal');"
        "var q=document.createElement('div');q.nonce='x';q.removeAttribute('nonce');q.removeAttributeNS(null,'nonce');"
        "q.toggleAttribute('nonce',false);assert(q.nonce==='x','a removal of no attribute leaves the slot');"
        "var w=document.createElement('div');w.setAttributeNS('urn:x','nonce','attr');w.nonce='slot';w.setAttribute('nonce','v');"
        "assert(w.nonce==='slot'&&w.getAttributeNS('urn:x','nonce')==='v','a qualified name finding a namespaced one leaves the slot');"
        "w.removeAttribute('nonce');assert(w.nonce==='slot'&&!w.hasAttributeNS('urn:x','nonce'),'as its removal does');"
        "var v=document.createElement('div');v.setAttributeNS('urn:x','nonce','a');assert(v.nonce==='','a namespaced one is not read');"
        "var g=document.createElementNS('http://www.w3.org/2000/svg','g');g.nonce='s';assert(g.nonce==='s','an SVG element');"
        "g.setAttribute('nonce','');g.nonce='a\\0b';"
        "assert(g.nonce==='a\\0b'&&g.cloneNode().nonce==='a\\0b','a NUL in the slot, and in its copy');",
        "members: the nonce slot");
    dom_script(&f, MEMBERS_ASSERT
        "var s=document.createElement('script');assert(s.async===true&&!s.hasAttribute('async'),'a made script forces async');"
        "assert(s.cloneNode().async===true,'and a clone');"
        "s.async=false;assert(s.async===false&&!s.hasAttribute('async'),'a set clears it');"
        "s.async=true;assert(s.async&&s.getAttribute('async')==='','true writes the attribute');"
        "var t=document.createElement('script');t.setAttribute('async','');t.removeAttribute('async');"
        "assert(t.async===false,'setting the attribute and removing it clear it');"
        "var u=document.createElement('script');u.removeAttribute('async');u.removeAttributeNS(null,'async');"
        "u.toggleAttribute('async',false);assert(u.async===true,'a removal of no attribute leaves it');"
        "var x=document.createElement('script');x.setAttributeNS('urn:x','async','');x.setAttribute('async','');"
        "assert(x.async===true&&!x.hasAttributeNS(null,'async'),'a qualified name finding a namespaced one leaves it');"
        "x.removeAttribute('async');assert(x.async===true&&!x.hasAttributeNS('urn:x','async'),'as its removal does');"
        "x.async=false;x.setAttributeNS('urn:x','async','');assert(x.async===false,'a namespaced one is not read');"
        "var n=document.createElementNS('http://www.w3.org/1999/xhtml','script');assert(n.async===true,'createElementNS');"
        "var h=document.createElement('div');h.innerHTML='<script><\\/script>';assert(h.firstChild.async===false,'nor one innerHTML parses');"
        "assert(h.cloneNode(true).firstChild.async===true,'but its copy does');",
        "members: a script's FORCE ASYNC");
    dom_script(&f, MEMBERS_ASSERT
        "var b=document.body;b.setAttribute('bgcolor','red');assert(document.bgColor==='red','the body\\'s');"
        "document.fgColor='blue';assert(b.getAttribute('text')==='blue');"
        "document.linkColor=null;assert(b.getAttribute('link')==='','null is empty');"
        "document.vlinkColor='v';document.alinkColor='a';"
        "assert(b.getAttribute('vlink')==='v'&&b.getAttribute('alink')==='a');"
        "var d=document.implementation.createHTMLDocument('');d.body.remove();"
        "assert(d.bgColor==='','no body reads empty');d.bgColor='x';assert(d.bgColor==='','and keeps nothing');"
        "var fs=d.documentElement.appendChild(d.createElement('frameset'));fs.setAttribute('bgcolor','f');"
        "assert(d.bgColor==='','a frameset is no body');d.fgColor='t';assert(!fs.hasAttribute('text'),'and takes nothing');"
        "b.removeAttribute('bgcolor');b.removeAttribute('text');b.removeAttribute('link');"
        "b.removeAttribute('vlink');b.removeAttribute('alink');",
        "members: Document's colours");
    dom_script(&f, MEMBERS_ASSERT
        "var e=document.createElement('div'),p=e.part;assert(p===e.part&&p.length===0,'one list');"
        "p.add('a','b');assert(e.getAttribute('part')==='a b');e.part='c d';assert(p.length===2&&p[0]==='c','PutForwards');"
        "throws('TypeError',()=>p.supports('a'));"
        "var g=document.createElementNS('http://www.w3.org/2000/svg','g');g.part.add('x');assert(g.getAttribute('part')==='x');",
        "members: part");
    /* What a set of undefined leaves, as Chrome 159 answers (the kit's
     * undef capture): a nullable reflection removes its attribute, a
     * LegacyNullToEmptyString one writes "undefined". */
    dom_script(&f, MEMBERS_ASSERT
        "var S='http://www.w3.org/2000/svg';"
        "[['div','ariaAtomic','aria-atomic','null false'],['div','role','role','null false'],"
        "['script','crossOrigin','crossorigin','null false'],['img','crossOrigin','crossorigin','null false'],"
        "['script','referrerPolicy','referrerpolicy','\"\" false'],['img','border','border','\"undefined\" true'],"
        "['iframe','marginHeight','marginheight','\"undefined\" true'],['link','crossOrigin','crossorigin','null false'],"
        "['video','crossOrigin','crossorigin','null false'],['audio','crossOrigin','crossorigin','null false'],"
        "['s:image','crossOrigin','crossorigin','null false']"
        "].forEach(function(r){var e=r[0].indexOf('s:')===0?document.createElementNS(S,r[0].slice(2)):document.createElement(r[0]);"
        "e.setAttribute(r[2],'x');e[r[1]]=undefined;var got=JSON.stringify(e[r[1]])+' '+e.hasAttribute(r[2]);"
        "assert(got===r[3],r[0]+'.'+r[1]+' set undefined: '+got);});",
        "members: a set of undefined");
    fixture_free(&f);
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "var b=document.body,e=b.appendChild(document.createElement('div')),t=b.appendChild(document.createElement('span'));"
        "t.id='target';e.setAttribute('aria-activedescendant','target');"
        "assert(e.ariaActiveDescendantElement===t,'by ID');"
        "var z=b.appendChild(document.createElement('em'));z.id='';var y=b.appendChild(document.createElement('b'));"
        "y.setAttribute('aria-activedescendant','');assert(y.ariaActiveDescendantElement===null,'an empty id names nothing');"
        "y.setAttribute('aria-labelledby','  ');assert(y.ariaLabelledByElements.length===0,'nor do spaces');"
        "z.remove();y.remove();"
        "var u=b.appendChild(document.createElement('i'));e.ariaActiveDescendantElement=u;"
        "assert(e.getAttribute('aria-activedescendant')===''&&e.ariaActiveDescendantElement===u,'set: an empty attribute');"
        "u.remove();assert(e.ariaActiveDescendantElement===null,'out of the tree reads null');b.appendChild(u);"
        "assert(e.ariaActiveDescendantElement===u,'and back');"
        "e.setAttribute('aria-activedescendant','target');assert(e.ariaActiveDescendantElement===t,'an attribute change clears it');"
        "e.ariaActiveDescendantElement=null;assert(!e.hasAttribute('aria-activedescendant'),'null removes');"
        "throws('TypeError',()=>{e.ariaActiveDescendantElement={}});"
        "assert(e.ariaLabelledByElements===null,'a list: null with nothing');"
        "e.setAttribute('aria-labelledby','target nope target');var l=e.ariaLabelledByElements;"
        "assert(Object.isFrozen(l)&&l.length===2&&l[0]===t&&l[1]===t,'by IDs');"
        "assert(e.ariaLabelledByElements===l,'the same list while the same');"
        "e.ariaLabelledByElements=[u,t];var m=e.ariaLabelledByElements;"
        "assert(m!==l&&m.length===2&&m[0]===u&&e.getAttribute('aria-labelledby')==='','set a list');"
        "assert(e.ariaLabelledByElements===m,'cached');"
        "throws('TypeError',()=>{e.ariaLabelledByElements=[u,{}]});assert(e.ariaLabelledByElements===m,'a refused set changes nothing');"
        "throws('TypeError',()=>{e.ariaLabelledByElements=5});"
        "var asked=0,shut=0,it={[Symbol.iterator](){var i=0;return{next(){i++;if(i>1)asked++;"
        "return i===1?{value:{},done:false}:{value:t,done:i>3};},return(){shut++;return{};}};}};"
        "throws('TypeError',()=>{e.ariaLabelledByElements=it});"
        "assert(asked===0&&shut===0&&e.ariaLabelledByElements===m,'a value that is no Element stops the iterable at once, "
        "unclosed, as Chrome: asked '+asked+', closed '+shut+', same '+(e.ariaLabelledByElements===m));"
        "e.ariaLabelledByElements=undefined;e.ariaActiveDescendantElement=u;e.ariaActiveDescendantElement=undefined;"
        "assert(e.ariaLabelledByElements===null&&!e.hasAttribute('aria-labelledby')&&"
        "e.ariaActiveDescendantElement===null&&!e.hasAttribute('aria-activedescendant'),'undefined removes, as null');"
        "var host=b.appendChild(document.createElement('div')),root=host.attachShadow({mode:'open'}),"
        "inner=root.appendChild(document.createElement('div'));"
        "inner.ariaActiveDescendantElement=t;assert(inner.ariaActiveDescendantElement===t,'a light element from a shadow tree');"
        "var deeper=root.appendChild(document.createElement('b'));e.ariaActiveDescendantElement=deeper;"
        "assert(e.ariaActiveDescendantElement===null,'a shadow tree\\'s element from the light tree is not');"
        "e.remove();t.remove();u.remove();host.remove();",
        "members: the aria element reflections");
    /* A set of null clears what was set before it removes the attribute,
     * so the element goes even when no attribute in no namespace is there
     * to remove (Chrome 159 reads null at the end of both). The set writes
     * by qualified name, so here it changes the namespaced attribute where
     * Chrome makes a plain one beside it: `plain` reads Chrome's true the
     * day DEBTS' "A reflection reads and writes its attribute by qualified
     * name, in any namespace" is paid. */
    dom_script(&f, MEMBERS_ASSERT
        "var b=document.body,t=b.appendChild(document.createElement('i')),e=b.appendChild(document.createElement('b'));"
        "e.setAttributeNS('urn:x','aria-activedescendant','');e.ariaActiveDescendantElement=t;"
        "var plain=e.hasAttributeNS(null,'aria-activedescendant');"
        "e.removeAttributeNS('urn:x','aria-activedescendant');"
        "assert(!plain&&e.ariaActiveDescendantElement===t,'kept past the namespaced attribute\\'s removal');"
        "e.ariaActiveDescendantElement=null;assert(e.ariaActiveDescendantElement===null,'null clears it');"
        "e.setAttributeNS('urn:x','aria-labelledby','');e.ariaLabelledByElements=[t];"
        "plain=e.hasAttributeNS(null,'aria-labelledby');e.removeAttributeNS('urn:x','aria-labelledby');"
        "assert(!plain&&e.ariaLabelledByElements[0]===t,'a list kept past it');"
        "e.ariaLabelledByElements=null;assert(e.ariaLabelledByElements===null,'and cleared by null');"
        "e.remove();t.remove();",
        "members: a set of null clears what was set, with no plain attribute to remove");
    /* A clone copies a clonable shadow root and a template's contents,
     * and with them their elements' nonce slots and their scripts' FORCE
     * ASYNC (Chrome 159, the kit's clonenonce and clonetemplate captures;
     * the nonce attribute is there because Chrome
     * carries no slot of an element never given an attribute: DEBTS, "A
     * clone carries every nonce slot"). */
    dom_script(&f, MEMBERS_ASSERT
        "var h=document.createElement('div'),r=h.attachShadow({mode:'open',clonable:true});"
        "var p=r.appendChild(document.createElement('p'));p.setAttribute('nonce','at');p.nonce='sl';"
        "var c=h.cloneNode();assert(c.shadowRoot!==null&&c.shadowRoot.firstChild.nonce==='sl','a shallow copy\\'s shadow root');"
        "assert(h.cloneNode(true).shadowRoot.firstChild.nonce==='sl','and a deep one\\'s');"
        "var o=document.createElement('section');o.appendChild(h);"
        "assert(o.cloneNode(true).firstChild.shadowRoot.firstChild.nonce==='sl','a host inside the copy');"
        "var s=document.createElement('div'),sr=s.attachShadow({mode:'open',clonable:true});sr.innerHTML='<script><\\/script>';"
        "assert(sr.firstChild.async===false&&s.cloneNode().shadowRoot.firstChild.async===true,'a copied shadow root\\'s script forces async');"
        "var tp=document.createElement('template'),tn=tp.content.appendChild(document.createElement('p'));"
        "tn.setAttribute('nonce','at');tn.nonce='tm';tp.content.appendChild(document.createElement('i')).innerHTML='<script><\\/script>';"
        "var tq=tp.cloneNode(true).content;"
        "assert(tq.firstChild.nonce==='tm','a template\\'s contents carry the slot');"
        "assert(tp.content.lastChild.firstChild.async===false&&tq.lastChild.firstChild.async===true,'and force async');"
        "var to=document.createElement('section');to.appendChild(tp);to.appendChild(document.createElement('b')).setAttribute('nonce','');"
        "to.lastChild.nonce='after';var tr=to.cloneNode(true);"
        "assert(tr.firstChild.content.firstChild.nonce==='tm'&&tr.lastChild.nonce==='after','and the walk climbs back out');",
        "members: a clone's shadow root and template contents");
    fixture_free(&f);
}

/* THE FORMS (slice 4a, MEMBERS.md): a row whose behaviour is a family's,
 * installed and brand-checked by members.c. HTMLOrSVGElement's focus and
 * blur and HTMLElement's click are on HTMLElement's, SVGElement's and
 * MathMLElement's prototypes and not Element's, as in Chrome 159; a
 * receiver of another interface throws; with the switch off the classic
 * surface keeps all three on Element's. */
static void members_form_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "var own=(o,k)=>Object.prototype.hasOwnProperty.call(o,k),S='http://www.w3.org/2000/svg';"
        "for(const k of ['click','focus','blur'])assert(!own(Element.prototype,k)&&own(HTMLElement.prototype,k),k);"
        "for(const k of ['focus','blur'])assert(own(SVGElement.prototype,k)&&own(MathMLElement.prototype,k),k);"
        "assert(!own(SVGElement.prototype,'click')&&!own(MathMLElement.prototype,'click'),'click is HTMLElement\\'s');"
        "var d=Object.getOwnPropertyDescriptor(HTMLElement.prototype,'focus');"
        "assert(d.writable&&d.configurable&&d.value.length===0&&d.value.name==='focus','an operation');"
        "var g=document.createElementNS(S,'g'),m=document.createElementNS('http://www.w3.org/1998/Math/MathML','mi');"
        "throws('TypeError',()=>HTMLElement.prototype.focus.call(g));"
        "throws('TypeError',()=>HTMLElement.prototype.click.call({}));"
        "throws('TypeError',()=>SVGElement.prototype.blur.call(document.body));"
        "throws('TypeError',()=>MathMLElement.prototype.focus.call(g));"
        "g.focus();g.blur();m.focus();m.blur();"
        "var n=0,b=document.body.appendChild(document.createElement('button'));"
        "b.onclick=()=>n++;b.click();assert(n===1,'click still clicks');b.remove();",
        "members: focus, blur and click are rows of HTMLElement, SVGElement and MathMLElement");
    fixture_free(&f);
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = false;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "var E=Object.getPrototypeOf(Object.getPrototypeOf(document.createElement('div')));"
        "while(E&&!Object.prototype.hasOwnProperty.call(E,'getAttribute'))E=Object.getPrototypeOf(E);"
        "for(const k of ['click','focus','blur'])assert(Object.prototype.hasOwnProperty.call(E,k),'classic Element '+k);"
        "var n=0,b=document.body.appendChild(document.createElement('button'));"
        "b.onclick=()=>n++;b.click();assert(n===1,'a classic click');b.remove();",
        "members: with the switch off, Element keeps click, focus and blur");
    fixture_free(&f);
}

#include "test_dom_members_mouse.inc"
#include "test_dom_members_reveal.inc"
#include "test_dom_members_visibility.inc"
#include "test_dom_members_decode.inc"
#include "test_dom_members_small.inc"
#include "test_dom_members_sampled.inc"
#include "test_dom_members_reflect.inc"
#include "test_dom_members_handlers.inc"
#include "test_dom_members_html.inc"

static void dom_members_cases(void)
{
    members_location_receiver_cases();
    members_style_cases();
    members_computed_cases();
    members_style_define_cases();
    members_computed_departed_cases();
    members_style_frame_cases();
    members_table_frame_cases();
    members_undrawn_table_cases();
    members_alias_cases();
    members_set_receiver_cases();
    members_steps_cases();
    members_form_cases();
    members_mouse_cases();
    members_reveal_cases();
    members_visibility_cases();
    members_decode_cases();
    members_small_cases();
    dom_members_sampled_cases();
    dom_members_reflect_cases();
    dom_members_link_as_cases();
    dom_members_aria_scope_cases();
    dom_members_aria_prototype_cases();
    members_handler_place_cases();
    members_uncounted_cases();
    members_mathml_cases();
    members_html_cases();
}
