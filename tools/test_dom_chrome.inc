/* THE CHROME AGENT'S OWN MEMBERS (libdom/chrome.c, CHROME_LIKE.md): there
 * under Chrome's agent with the descriptors Chrome 158 gives them (the
 * reference capture's navigatorShape and interfaces), absent under any
 * other agent, and put in place and taken away as the host sets one agent
 * after another. */

static const char *chrome_agent;
static const char *chrome_agent_of(void *opaque)
{
    (void)opaque;
    return chrome_agent;
}

#define CHROME_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}"
#define CHROME_UA "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) " \
                  "Chrome/158.0.0.0 Safari/537.36"
#define FIREFOX_UA "Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:158.0) Gecko/20100101 Firefox/158.0"

/* An accessor on Navigator.prototype as the reference describes one:
 * enumerable, configurable, a getter named "get <name>" of length 0, no
 * setter, the getter refusing anything but the navigator. */
#define CHROME_GETTER "function getter(n){var d=Object.getOwnPropertyDescriptor(Navigator.prototype,n);" \
    "assert(d&&typeof d.get==='function'&&d.set===undefined&&d.enumerable&&d.configurable,n+': the descriptor');" \
    "assert(d.get.name==='get '+n&&d.get.length===0,n+': '+d.get.name+' '+d.get.length);" \
    "assert(!navigator.hasOwnProperty(n),n+': the prototype\\'s, not the navigator\\'s');" \
    "var r;try{d.get.call({})}catch(e){r=e.name}assert(r==='TypeError',n+': refuses another this');}"

/* The host's timing for window.chrome's cases: an origin, the response
 * at 2.5 ms and DOMContentLoaded's end at 40.25 ms, the load not reached,
 * and the clock at 100 ms. */
static os64_dom_timing_t chrome_timing;
static uint64_t chrome_now;
static void chrome_timing_of(void *opaque, os64_dom_timing_t *out) { (void)opaque; *out = chrome_timing; }
static uint64_t chrome_now_of(void *opaque) { (void)opaque; return chrome_now; }

/* window.chrome as Chrome 158 has it (the reference's `chrome` shape), its
 * values as Chromium's loadtimes_bindings.cc and app_hooks_delegate.cc
 * make them for a page that is no installed app. */
static void dom_chrome_window_cases(void)
{
    chrome_timing = (os64_dom_timing_t){.origin_us = 1000000, .origin_epoch_us = 1700000000123456};
    for (int i = 0; i < OS64_DOM_TIMING_COUNT; i++) chrome_timing.at[i] = OS64_DOM_TIMING_NOT_YET;
    chrome_timing.at[OS64_DOM_TIMING_FETCH_START] = 0;
    chrome_timing.at[OS64_DOM_TIMING_RESPONSE_START] = 2500;
    chrome_timing.at[OS64_DOM_TIMING_DOM_CONTENT_LOADED_END] = 40250;
    chrome_now = 1000000 + 100000;
    static const struct { const char *url; os64_dom_navigation_type_t type; const char *script; } kPages[] = {
        {"https://example.test/a", OS64_DOM_NAVIGATE,
         "assert(t.navigationType==='Other'&&c.tran===15,'a navigation');"
         "assert(t.wasNpnNegotiated===true&&t.npnNegotiatedProtocol==='http/1.1'&&t.connectionInfo==='http/1.1','tls');"},
        {"http://example.test/b", OS64_DOM_NAVIGATE_RELOADED,
         "assert(t.navigationType==='Reload'&&c.tran===16,'a reload');"
         "assert(t.wasNpnNegotiated===false&&t.npnNegotiatedProtocol==='unknown'&&t.connectionInfo==='http/1.1','http');"},
        {"about:blank", OS64_DOM_NAVIGATE_TRAVERSED,
         "assert(t.navigationType==='BackForward'&&c.tran===6,'a traversal');"
         "assert(t.wasNpnNegotiated===false&&t.npnNegotiatedProtocol==='unknown'&&t.connectionInfo==='unknown','no wire');"},
    };
    for (size_t i = 0; i < sizeof(kPages) / sizeof(kPages[0]); i++) {
        chrome_timing.type = kPages[i].type;
        os64_dom_options_t options = os64_dom_default_options();
        options.url = kPages[i].url;
        options.timing = chrome_timing_of;
        options.now_us = chrome_now_of;
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) return;
        chrome_agent = CHROME_UA;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        char source[4096];
        snprintf(source, sizeof(source), CHROME_ASSERT
            "var t=chrome.loadTimes(),c=chrome.csi();"
            "assert(Object.keys(t).join()==='requestTime,startLoadTime,commitLoadTime,finishDocumentLoadTime,"
            "finishLoadTime,firstPaintTime,firstPaintAfterLoadTime,navigationType,wasFetchedViaSpdy,"
            "wasNpnNegotiated,npnNegotiatedProtocol,wasAlternateProtocolAvailable,connectionInfo',Object.keys(t).join());"
            "assert(t.requestTime===1700000000.123&&t.startLoadTime===t.requestTime,'seconds: '+t.requestTime);"
            "assert(t.commitLoadTime===1700000000.125&&t.finishDocumentLoadTime===1700000000.163,'milestones');"
            "assert(t.finishLoadTime===0&&t.firstPaintTime===0&&t.firstPaintAfterLoadTime===0,'not reached');"
            "assert(t.wasFetchedViaSpdy===false&&t.wasAlternateProtocolAvailable===false,'no spdy');"
            "assert(Object.keys(c).join()==='startE,onloadT,pageT,tran',Object.keys(c).join());"
            "assert(c.startE===1700000000123&&c.onloadT===1700000000163&&c.pageT===100,'csi '+JSON.stringify(c));"
            "assert(chrome.loadTimes()!==t&&chrome.csi()!==c,'a new object each call');"
            "%s", kPages[i].script);
        dom_script(&f, source, "chrome-load-times");
        fixture_free(&f);
    }

    /* A milestone reached at the origin, or so soon after that its time
     * cut to performance's grain is the origin's, is reached: it reads the
     * origin's time, where one not reached reads 0. */
    chrome_timing.at[OS64_DOM_TIMING_RESPONSE_START] = 40;
    chrome_timing.at[OS64_DOM_TIMING_DOM_CONTENT_LOADED_END] = 0;
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://example.test/";
    options.timing = chrome_timing_of;
    options.now_us = chrome_now_of;
    DomFixture early = fixture_new(&options);
    if (!fixture_ready(&early)) return;
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(early.binding, chrome_agent_of, NULL);
    dom_script(&early, CHROME_ASSERT
        "var t=chrome.loadTimes(),c=chrome.csi();"
        "assert(t.commitLoadTime===1700000000.123&&t.finishDocumentLoadTime===1700000000.123,"
        "'reached at the origin: '+t.commitLoadTime+' '+t.finishDocumentLoadTime);"
        "assert(c.onloadT===1700000000123,'csi: '+c.onloadT);"
        "assert(t.finishLoadTime===0,'the load is not reached');",
        "chrome-load-times-at-origin");
    fixture_free(&early);

    options = os64_dom_default_options();
    options.url = "https://example.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT
        "var d=Object.getOwnPropertyDescriptor(window,'chrome');"
        "assert(d&&d.writable&&d.enumerable&&d.configurable&&typeof d.value==='object','window.chrome, a data property');"
        "assert(Object.getPrototypeOf(chrome)===Object.prototype&&Object.keys(chrome).join()==='loadTimes,csi,app',"
        "Object.keys(chrome).join());"
        "['loadTimes','csi'].forEach(function(n){var f=chrome[n];"
        "assert(f.name===''&&f.length===0,n+': unnamed');"
        "var p=Object.getOwnPropertyDescriptor(f,'prototype');"
        "assert(p&&p.writable&&!p.enumerable&&!p.configurable&&p.value.constructor===f,n+': its prototype');"
        "assert(!Object.getOwnPropertyDescriptor(p.value,'constructor').enumerable,n+': constructor hidden');"
        "assert(typeof new f()==='object',n+': a constructor');});"
        "var a=chrome.app;"
        "assert(Object.keys(a).join()==='isInstalled,getDetails,getIsInstalled,installState,runningState,"
        "InstallState,RunningState',Object.keys(a).join());"
        "assert(a.isInstalled===false&&a.getIsInstalled()===false&&a.getDetails()===null&&"
        "a.runningState()==='cannot_run','not an app');"
        "assert(JSON.stringify(a.InstallState)==='{\"DISABLED\":\"disabled\",\"INSTALLED\":\"installed\","
        "\"NOT_INSTALLED\":\"not_installed\"}','InstallState');"
        "assert(JSON.stringify(a.RunningState)==='{\"CANNOT_RUN\":\"cannot_run\",\"READY_TO_RUN\":\"ready_to_run\","
        "\"RUNNING\":\"running\"}','RunningState');"
        "['getDetails','getIsInstalled','installState','runningState'].forEach(function(n){var f=a[n];"
        "assert(f.name===n&&f.length===0&&!('prototype' in f),n+': named, no prototype');"
        "var e;try{new f()}catch(x){e=x.name}assert(e==='TypeError',n+': no constructor');});"
        "var m;try{a.getIsInstalled(1)}catch(x){m=x}"
        "assert(m instanceof TypeError&&m.message==='Error in invocation of app.getIsInstalled(): No matching signature.',"
        "String(m));m=null;"
        "try{a.installState()}catch(x){m=x}"
        "assert(m instanceof TypeError&&m.message==='Error in invocation of app.installState(function callback): "
        "No matching signature.',String(m));"
        /* The callback is called as Chrome 159 calls it (CHROME_LIKE.md
         * CL.4): later, after a timeout of no delay set before it, with
         * the one argument and the window as `this` even for a strict
         * function. The ids a page can guess clear nothing of it. */
        "window.states=[];var id=setTimeout(function(){states.push('timeout')},0);"
        "assert(a.installState(function(s){'use strict';states.push(s,this===window,arguments.length)})===undefined,"
        "'installState answers later');"
        "clearTimeout(id+1);clearInterval(id+1);"
        "assert(states.length===0,'not at once');",
        "chrome-window");
    os64_js_outcome_t outcome;
    for (int fired = 0; fired < 2; fired++)
        check(os64_dom_timer_fire(f.binding, os64_dom_timer_next(f.binding), &outcome) && outcome.status == OS64_JS_OK,
              "chrome: installState's answer is a task");
    check(os64_dom_timer_next(f.binding) == UINT64_MAX, "chrome: installState's answer is one task");
    dom_script(&f, CHROME_ASSERT "assert(states.join()==='timeout,not_installed,true,1',states.join());",
               "chrome-install-state");
    fixture_free(&f);
}

/* navigator.userAgentData as Chrome 158 on Windows has it: the
 * reference's uaData (brands, mobile, platform, the prototype's own names
 * and tag, and the high-entropy values it gave for every hint), with
 * Blink's behaviour from navigator_ua_data.cc: a [SecureContext] member,
 * the hints answered in a task, keyed by name, and a bad argument a
 * rejection. */
#define CHROME_BRANDS "[{\"brand\":\"Chromium\",\"version\":\"158\"},{\"brand\":\"Not.A/Brand\",\"version\":\"24\"}," \
                      "{\"brand\":\"Google Chrome\",\"version\":\"158\"}]"
static void dom_chrome_ua_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://example.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT CHROME_GETTER
        "getter('userAgentData');var u=navigator.userAgentData;"
        "assert(u===navigator.userAgentData&&u instanceof NavigatorUAData,'one instance');"
        "assert(Object.prototype.toString.call(u)==='[object NavigatorUAData]','its tag');"
        "assert(Object.getOwnPropertyNames(NavigatorUAData.prototype).sort().join()==="
        "'brands,constructor,getHighEntropyValues,mobile,platform,toJSON','the prototype');"
        "var e;try{new NavigatorUAData()}catch(x){e=x.name}assert(e==='TypeError','Illegal constructor');"
        "assert(JSON.stringify(u.brands)===" "'" CHROME_BRANDS "'" ",JSON.stringify(u.brands));"
        "assert(u.brands===u.brands&&Object.isFrozen(u.brands),'one frozen list');"
        "assert(u.mobile===false&&u.platform==='Windows','not mobile, Windows');"
        "var j=u.toJSON();assert(Object.keys(j).join()==='brands,mobile,platform'&&j.brands!==u.brands&&"
        "!Object.isFrozen(j.brands)&&JSON.stringify(j.brands)===JSON.stringify(u.brands),'toJSON');"
        "assert(u.toJSON()!==j&&JSON.stringify(u)===JSON.stringify(j),'a new one each call');"
        "e=null;try{Object.getOwnPropertyDescriptor(NavigatorUAData.prototype,'platform').get.call(navigator)}"
        "catch(x){e=x.name}assert(e==='TypeError','a getter refuses another this');"
        "window.high=window.low=window.rejected=null;"
        "u.getHighEntropyValues(['wow64','architecture','bitness','formFactors','fullVersionList','model',"
        "'platformVersion','uaFullVersion','nonsense']).then(function(v){high=v});"
        "u.getHighEntropyValues([]).then(function(v){low=v});"
        "var p=u.getHighEntropyValues();assert(p instanceof Promise,'a bad call still answers a promise');"
        "p.catch(function(x){rejected=x.name});"
        "u.getHighEntropyValues.call({},[]).catch(function(x){window.wrongThis=x.name});",
        "chrome-ua");
    dom_script(&f, CHROME_ASSERT "assert(high===null&&low===null&&rejected==='TypeError'&&wrongThis==='TypeError',"
               "'answered in a task, refused at once');", "chrome-ua-later");
    for (int i = 0; i < 2; i++) {
        os64_js_outcome_t outcome;
        check(os64_dom_timer_fire(f.binding, os64_dom_timer_next(f.binding), &outcome) && outcome.status == OS64_JS_OK,
              "chrome: getHighEntropyValues answers in a task");
    }
    dom_script(&f, CHROME_ASSERT
        "assert(JSON.stringify(high)==='{\"architecture\":\"x86\",\"bitness\":\"64\",\"brands\":" CHROME_BRANDS ","
        "\"formFactors\":[\"Desktop\"],\"fullVersionList\":[{\"brand\":\"Chromium\",\"version\":\"158.0.8127.108\"},"
        "{\"brand\":\"Not.A/Brand\",\"version\":\"24.0.0.0\"},{\"brand\":\"Google Chrome\",\"version\":\"158.0.8127.108\"}],"
        "\"mobile\":false,\"model\":\"\",\"platform\":\"Windows\",\"platformVersion\":\"10.0.0\","
        "\"uaFullVersion\":\"158.0.8127.108\",\"wow64\":false}',JSON.stringify(high));"
        "assert(Object.keys(low).join()==='brands,mobile,platform'&&low.brands!==navigator.userAgentData.brands,"
        "'the three it always gives');",
        "chrome-ua-high");
    /* Window Management's screen.isExtended, [SecureContext]: false, os64
     * showing its desktop on one display; Screen's last member, as Chrome
     * 159 lists it; gone again under another agent. */
    dom_script(&f, CHROME_ASSERT CHROME_GETTER
        "assert(screen.isExtended===false,'one display');"
        "var p=Screen.prototype,d=Object.getOwnPropertyDescriptor(p,'isExtended');"
        "assert(d&&d.get.name==='get isExtended'&&d.set===undefined&&d.enumerable&&d.configurable,'an attribute');"
        "var k=Object.keys(p);assert(k[k.length-1]==='isExtended','Screen\\'s last: '+k.join());"
        "var e;try{d.get.call({})}catch(x){e=x}assert(e instanceof TypeError&&e.message==='Illegal invocation','on a screen only');",
        "chrome-screen-extended");
    chrome_agent = FIREFOX_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT "assert(!('isExtended' in screen),'Chrome\\'s alone');", "chrome-screen-extended-away");
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT "assert(screen.isExtended===false,'back');", "chrome-screen-extended-back");
    fixture_free(&f);

    /* A page that is no secure context: the interface, not the member. */
    options = os64_dom_default_options();
    options.url = "http://example.test/";
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT "assert(typeof NavigatorUAData==='function'&&!('userAgentData' in navigator)&&"
               "!Navigator.prototype.hasOwnProperty('userAgentData'),'[SecureContext]');", "chrome-ua-insecure");
    dom_script(&f, CHROME_ASSERT "assert(!('isExtended' in screen),'[SecureContext]');", "chrome-screen-extended-insecure");
    /* The rest as Chrome 159 has them on such a page (CHROME_LIKE.md
     * § 4): deviceMemory is [SecureContext] too, and what is not is there. */
    dom_script(&f, CHROME_ASSERT
        "assert(!('deviceMemory' in navigator)&&!Navigator.prototype.hasOwnProperty('deviceMemory'),'[SecureContext]');"
        "assert(navigator.doNotTrack===null&&Navigator.prototype.hasOwnProperty('doNotTrack'),'doNotTrack');"
        "assert(navigator.pdfViewerEnabled===true&&navigator.plugins.length===5&&navigator.mimeTypes.length===2,'the plugins');"
        "assert(Object.keys(chrome).join()==='loadTimes,csi,app','window.chrome');"
        "assert(String(Array.prototype.push)==='function push() { [native code] }','how a native function prints');",
        "chrome-insecure-members");
    fixture_free(&f);
}
#undef CHROME_BRANDS

/* How a function prints under the Chrome agent: the reference's fnPrint,
 * text for text, and the engine's own three lines under another agent,
 * with the toString put in place and taken away as the agent changes. */
#define CHROME_NATIVE(name) "'function " name "() { [native code] }'"
static void dom_chrome_to_string_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://example.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, CHROME_ASSERT "window.engineToString=Function.prototype.toString;"
               "assert([].push.toString()==='function push() {\\n    [native code]\\n}','the engine prints three lines');",
               "chrome-to-string-before");
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT
        "function is(f,text){var t=Function.prototype.toString.call(f);assert(t===text,JSON.stringify(t)+' not '+text);}"
        "is([].push," CHROME_NATIVE("push") ");is(Function.prototype.toString," CHROME_NATIVE("toString") ");"
        "is(eval," CHROME_NATIVE("eval") ");assert(eval.toString().length===33,'eval prints in 33');"
        "is(setTimeout," CHROME_NATIVE("setTimeout") ");is(fetch," CHROME_NATIVE("fetch") ");"
        "is(document.createElement," CHROME_NATIVE("createElement") ");"
        "is(Object.getOwnPropertyDescriptor(Navigator.prototype,'userAgent').get," CHROME_NATIVE("get userAgent") ");"
        "is(Object.getOwnPropertyDescriptor(Navigator.prototype,'webdriver').get," CHROME_NATIVE("get webdriver") ");"
        "is(HTMLElement," CHROME_NATIVE("HTMLElement") ");is(Navigator," CHROME_NATIVE("Navigator") ");"
        "is(Object.defineProperty," CHROME_NATIVE("defineProperty") ");"
        "function a(){}is(a.bind(null),'function () { [native code] }');"
        "function p(){}var proxied=new Proxy(p,{});is(proxied,'function () { [native code] }');"
        "is(class A { m() {} },'class A { m() {} }');is((x) => x + 1,'(x) => x + 1');"
        "is(async function f() {},'async function f() {}');"
        "var weird={['x']:function(){ /* [native code] */ }};is(weird.x,'function(){ /* [native code] */ }');"
        "var d=Object.getOwnPropertyDescriptor(Function.prototype,'toString');"
        "assert(d.writable&&d.configurable&&!d.enumerable,'toString\\'s descriptor');"
        "assert(d.value.name==='toString'&&d.value.length===0&&!('prototype' in d.value),'toString is named, of length 0');"
        "assert(d.value!==engineToString,'Chrome\\'s toString is put in place');"
        "var e;try{Function.prototype.toString.call({})}catch(x){e=x}"
        "assert(e instanceof TypeError&&e.message===\"Function.prototype.toString requires that 'this' be a Function\","
        "String(e));window.chromeToString=d.value;",
        "chrome-to-string");
    chrome_agent = FIREFOX_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT "assert(Function.prototype.toString===engineToString,'the engine\\'s is back');"
               "assert([].push.toString()==='function push() {\\n    [native code]\\n}','three lines again');",
               "chrome-to-string-away");
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT "assert(Function.prototype.toString===chromeToString,'the same one again');"
               "Function.prototype.toString=function mine(){return 'mine'};",
               "chrome-to-string-back");
    chrome_agent = FIREFOX_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT "assert(Function.prototype.toString.name==='mine','a page\\'s own is kept');",
               "chrome-to-string-page");
    fixture_free(&f);
}

/* A `name` getter a page puts on Chrome's toString, which prints a
 * function, ends, at the toString's first call as later: learning the
 * two classes runs none of a page's code, and the getter's answer is the
 * name printed, as the engine prints any native function's. Once the
 * binding is closed it answers as the engine's does. */
static void dom_chrome_to_string_held_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://example.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT
        "Object.defineProperty(Function.prototype.toString,'name',{get(){return String(()=>1)},configurable:true});"
        "assert(String(function f(){})==='function f(){}','a script\\'s function, its first print');"
        "var t=String(Function.prototype.toString);"
        "assert(t==='function ()=>1() { [native code] }',t);"
        "function a(){}assert(String(a.bind(null))==='function () { [native code] }','a bound function');"
        "assert(String(new Proxy(a,{}))==='function () { [native code] }','a proxy');"
        "assert(String([].push)===" CHROME_NATIVE("push") ",'a later print');"
        "window.held=Function.prototype.toString;",
        "chrome-to-string-name-getter");
    os64_dom_drain(f.binding);
    dom_script(&f, CHROME_ASSERT
        "var t=held.call([].push);assert(t==='function push() {\\n    [native code]\\n}',JSON.stringify(t));"
        "function b(){}assert(held.call(b)==='function b(){}','a script\\'s function, closed');",
        "chrome-to-string-closed");
    fixture_free(&f);
}
#undef CHROME_NATIVE

/* THE AGENT CHANGES UNDER A LIVE PAGE (CHROME_LIKE.md § 4's table): every
 * read follows the agent last set, together, and nothing answers for the
 * one before. The page replaces bind, Proxy and window.Function before
 * Chrome's agent first arrives, which Chrome's toString never sees. */
#define CHROME_120_UA "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) " \
                      "Chrome/120.0.0.0 Safari/537.36"
#define CHROME_ENGINE_PUSH "'function push() {\\n    [native code]\\n}'"
#define CHROME_V8_PUSH "'function push() { [native code] }'"
/* What a page sees of its agent, one line: the agent, vendor, productSub,
 * window.chrome, the plugins, how push prints, userAgentData; and a
 * brand list's real brands, the made-up one left out. */
#define CHROME_SIG "function sig(){return [navigator.userAgent,navigator.vendor,navigator.productSub,typeof window.chrome," \
    "navigator.plugins.length,String(Array.prototype.push),'userAgentData' in navigator].join('|')}" \
    "function versions(b){return b.filter(function(x){return x.brand.indexOf('Not')!==0})" \
    ".map(function(x){return x.brand+'/'+x.version}).sort().join()}"
/* 1 when the realm's Error holds both of V8's members, 0 when it holds
 * neither, -1 otherwise: the two come and go with the dialect (CL.12). */
static int chrome_error_members(JSContext *ctx)
{
    static const char *const names[] = { "captureStackTrace", "stackTraceLimit" };
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue error = JS_GetPropertyStr(ctx, global, "Error");
    int held = 0;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        JSAtom name = JS_NewAtom(ctx, names[i]);
        int has = name == JS_ATOM_NULL ? -1 : JS_GetOwnProperty(ctx, NULL, error, name);
        JS_FreeAtom(ctx, name);
        if (has < 0) held = -1;
        else if (held >= 0) held += has;
    }
    JS_FreeValue(ctx, error);
    JS_FreeValue(ctx, global);
    return held < 0 ? -1 : held == 2 ? 1 : held == 0 ? 0 : -1;
}
/* The agent set, Chrome's members expected in or not (`shown`): the
 * engine's error dialect is V8's exactly while they are in. */
static void chrome_agent_shown(DomFixture *f, const char *agent, bool shown)
{
    chrome_agent = agent;
    os64_dom_set_user_agent(f->binding, chrome_agent_of, NULL);
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_context(f->runtime, OS64_JS_ABI_ID, &outcome);
    JSErrorDialect expected = shown ? JS_ERROR_DIALECT_V8 : JS_ERROR_DIALECT_DEFAULT;
    check(ctx != NULL && JS_GetErrorDialect(ctx) == expected, "chrome: the error dialect follows the agent");
    check(ctx != NULL && chrome_error_members(ctx) == shown,
          "chrome: Error holds captureStackTrace and stackTraceLimit exactly under V8's dialect");
}
static void chrome_agent_now(DomFixture *f, const char *agent)
{
    chrome_agent_shown(f, agent, strstr(agent, "Chrome/") != NULL);
}
static void dom_chrome_agent_change_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://example.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    chrome_agent_now(&f, FIREFOX_UA);
    dom_script(&f, CHROME_ASSERT CHROME_SIG
        "assert(sig()==='" FIREFOX_UA "||20100101|undefined|0|'+" CHROME_ENGINE_PUSH "+'|false',sig());"
        "window.engineToString=Function.prototype.toString;window.realBind=Function.prototype.bind;"
        "window.RealProxy=Proxy;window.RealFunction=Function;"
        "Function.prototype.bind=function(){throw Error('the page\\'s bind')};"
        "window.Proxy=function(){throw Error('the page\\'s Proxy')};window.Function=function Function(){};",
        "chrome-change-firefox");
    chrome_agent_now(&f, CHROME_UA);
    dom_script(&f, CHROME_ASSERT CHROME_SIG
        "assert(sig()==='" CHROME_UA "|Google Inc.|20030107|object|5|'+" CHROME_V8_PUSH "+'|true',sig());"
        "assert(String(realBind.call(function a(){},null))==='function () { [native code] }','a bound function');"
        "assert(String(new RealProxy(function p(){},{}))==='function () { [native code] }','a proxy');"
        "var t=Object.getOwnPropertyDescriptor(RealFunction.prototype,'toString').value;"
        "assert(t!==engineToString&&t.name==='toString','Chrome\\'s, on the realm\\'s Function.prototype');"
        "assert(!Function.prototype.hasOwnProperty('toString'),'not on the page\\'s Function');"
        "window.ua=navigator.userAgentData;window.brands158=ua.brands;window.chrome158=window.chrome;"
        "window.chromeToString=t;window.firstPlugin=navigator.plugins[0];"
        "window.memory=Object.getOwnPropertyDescriptor(Navigator.prototype,'deviceMemory').get;"
        "assert(versions(ua.brands)==='Chromium/158,Google Chrome/158',versions(ua.brands));"
        /* V8's stack, its two members on Error and its own-key orders. */
        "function made(){return new Error('x')}var st=made().stack.split('\\n');"
        "assert(st[0]==='Error: x'&&/^    at made \\(chrome-change-158:1:\\d+\\)$/.test(st[1]),st.join('|'));"
        "assert(Object.getOwnPropertyNames(made()).join()==='stack,message',Object.getOwnPropertyNames(made()).join());"
        "assert(Error.stackTraceLimit===10&&Error.captureStackTrace.length===2,'Error\\'s members');"
        "var held={};Error.captureStackTrace(held);assert(/^Error\\n    at /.test(held.stack),held.stack);"
        "var bad=null;try{RealFunction('(')}catch(e){bad=e}"
        "assert(bad instanceof SyntaxError&&!bad.hasOwnProperty('fileName')&&!bad.hasOwnProperty('lineNumber'),"
        "'a SyntaxError has no fileName or lineNumber');"
        "window.keptCapture=Error.captureStackTrace;"
        /* V8's and Blink's words (the reference report's fnPrint, and the
         * kit's chrome_ctor.txt for what the report does not try). */
        "window.words=function(f){try{f()}catch(e){return e.name+': '+e.message}return 'none'};"
        "var ill=\"TypeError: Failed to construct 'Navigator': Illegal constructor\";"
        "assert(words(function(){new Navigator()})===ill,words(function(){new Navigator()}));"
        "assert(words(function(){Reflect.construct(Navigator,[],Object)})===ill,'the interface\\'s own name');"
        "Object.defineProperty(Navigator,'name',{value:'X',configurable:true});"
        "assert(words(function(){new Navigator()})===ill,'whatever the page made of its name');"
        "assert(words(function(){Navigator()})==='TypeError: Illegal constructor','a call');"
        "assert(words(function(){new HTMLElement()})===\"TypeError: Failed to construct 'HTMLElement': Illegal constructor\","
        "words(function(){new HTMLElement()}));"
        "assert(words(function(){return Navigator.prototype.userAgent})==='TypeError: Illegal invocation',"
        "words(function(){return Navigator.prototype.userAgent}));"
        "assert(words(function(){return memory.call({})})==='TypeError: Illegal invocation','Chrome\\'s own member');"
"window.borrowed=function(){var g=function(n,k){return Object.getOwnPropertyDescriptor(window[n].prototype,k).get};"
        "return [['Navigator','userAgent'],['Screen','width'],['PluginArray','length'],['MimeTypeArray','length']]"
        ".map(function(m){return words(function(){return g(m[0],m[1]).call({})})}).join('|')};"
        "assert(borrowed()==='TypeError: Illegal invocation|TypeError: Illegal invocation|TypeError: Illegal invocation|"
        "TypeError: Illegal invocation',borrowed());"
        "assert(words(function(){new 5})==='TypeError: 5 is not a constructor','V8\\'s words');",
        "chrome-change-158");
    /* A typed Chrome agent of another major is a change. */
    chrome_agent_now(&f, CHROME_120_UA);
    dom_script(&f, CHROME_ASSERT CHROME_SIG
        "assert(sig()==='" CHROME_120_UA "|Google Inc.|20030107|object|5|'+" CHROME_V8_PUSH "+'|true',sig());"
        "assert(navigator.userAgentData===ua&&ua.brands!==brands158&&Object.isFrozen(ua.brands)&&ua.brands===ua.brands,"
        "'the same NavigatorUAData, a new frozen list');"
        "assert(versions(ua.brands)==='Chromium/120,Google Chrome/120',versions(ua.brands));"
        "assert(versions(ua.toJSON().brands)==='Chromium/120,Google Chrome/120','toJSON');"
        "assert(window.chrome!==chrome158&&typeof chrome.loadTimes==='function','a new window.chrome');"
        "assert(navigator.plugins[0]===firstPlugin&&RealFunction.prototype.toString===chromeToString,'the same objects');"
        "window.high=null;ua.getHighEntropyValues(['uaFullVersion','fullVersionList']).then(function(v){high=v});",
        "chrome-change-120");
    os64_js_outcome_t outcome;
    check(os64_dom_timer_fire(f.binding, os64_dom_timer_next(f.binding), &outcome) && outcome.status == OS64_JS_OK,
          "chrome: the hints answer in a task");
    dom_script(&f, CHROME_ASSERT CHROME_SIG
        "assert(high&&high.uaFullVersion==='120.0.0.0'&&versions(high.fullVersionList)==="
        "'Chromium/120.0.0.0,Google Chrome/120.0.0.0',JSON.stringify(high));",
        "chrome-change-120-hints");
    /* Back to another agent: nothing a page kept answers for Chrome. */
    chrome_agent_now(&f, FIREFOX_UA);
    dom_script(&f, CHROME_ASSERT CHROME_SIG
        "assert(sig()==='" FIREFOX_UA "||20100101|undefined|0|'+" CHROME_ENGINE_PUSH "+'|false',sig());"
        "assert(RealFunction.prototype.toString===engineToString,'the engine\\'s is back');"
        "assert(chromeToString.call([].push)===" CHROME_ENGINE_PUSH ",'a kept Chrome toString prints as the engine');"
        "function refused(f){try{f()}catch(e){return e instanceof TypeError}return false}"
        "assert(refused(function(){return ua.brands})&&refused(function(){return ua.toJSON()}),'a kept NavigatorUAData');"
        "assert(refused(function(){return memory.call(navigator)}),'a kept getter');"
        "assert(refused(function(){return chrome158.loadTimes()})&&refused(function(){return chrome158.app.getDetails()}),"
        "'a kept window.chrome');"
        "assert(!('captureStackTrace' in Error)&&!('stackTraceLimit' in Error)&&refused(function(){keptCapture({})}),"
        "'a kept captureStackTrace');"
        "assert(new Error('x').stack.indexOf('Error: x')!==0,'QuickJS\\'s stack again');"
        "assert(words(function(){new Navigator()})==='TypeError: Illegal constructor'&&"
        "words(function(){return Navigator.prototype.userAgent})==='TypeError: Expected a Navigator'&&"
        "words(function(){new 5})==='TypeError: not a function','the binding\\'s and QuickJS\\'s words again');"
        "assert(borrowed()==='TypeError: Expected a Navigator|TypeError: Expected a Screen|TypeError: Expected a PluginArray|"
        "TypeError: Expected a MimeTypeArray',borrowed());"
        "window.rejected=null;ua.getHighEntropyValues([]).catch(function(e){rejected=e.name});",
        "chrome-change-back");
    dom_script(&f, CHROME_ASSERT "assert(rejected==='TypeError','a kept getHighEntropyValues rejects');",
               "chrome-change-back-rejected");
    /* Chrome 158 again, another agent, then Chrome 120: the brands are
     * 120's, whatever major they were last made for. */
    chrome_agent_now(&f, CHROME_UA);
    chrome_agent_now(&f, FIREFOX_UA);
    chrome_agent_now(&f, CHROME_120_UA);
    dom_script(&f, CHROME_ASSERT CHROME_SIG
        "assert(versions(navigator.userAgentData.brands)==='Chromium/120,Google Chrome/120',"
        "versions(navigator.userAgentData.brands));",
        "chrome-change-158-away-120");
    /* A toString the page puts there under another agent is kept when
     * Chrome's agent comes, and so is what the page keeps on the
     * prototypes Chrome's members go on: a helper stays hidden and keeps
     * its name, a getter keeps its own. */
    chrome_agent_now(&f, FIREFOX_UA);
    dom_script(&f, CHROME_ASSERT "RealFunction.prototype.toString=function mine(){return 'mine'};"
               "[Navigator.prototype,Screen.prototype].forEach(function(p){"
               "Object.defineProperty(p,'helper',{value:function named(){},writable:true,configurable:true});"
               "Object.defineProperty(p,'peek',{get:function looked(){return 1},configurable:true});});",
               "chrome-change-mine");
    chrome_agent_now(&f, CHROME_UA);
    dom_script(&f, CHROME_ASSERT "assert(RealFunction.prototype.toString.name==='mine','a page\\'s own is kept');"
               "assert(navigator.vendor==='Google Inc.'&&typeof chrome==='object','the rest arrived');"
               "assert('deviceMemory' in navigator&&'isExtended' in screen,'on both prototypes');"
               "[Navigator.prototype,Screen.prototype].forEach(function(p){"
               "var h=Object.getOwnPropertyDescriptor(p,'helper'),k=Object.getOwnPropertyDescriptor(p,'peek');"
               "assert(!h.enumerable&&h.writable&&h.configurable&&h.value.name==='named',"
               "'the page\\'s helper as it was: '+h.enumerable+' '+h.value.name);"
               "assert(!k.enumerable&&k.get.name==='looked','the page\\'s getter as it was: '+k.get.name);});",
               "chrome-change-mine-kept");
    fixture_free(&f);
}

/* A PAGE'S OWN PROPERTY THAT CANNOT BE REPLACED, in the way of one of
 * Chrome's members when Chrome's agent comes (CHROME_LIKE.md § 4's row):
 * the page is left with none of them rather than some, its property
 * stays, and setting the agent again ends the same way. The first case
 * puts nothing in the way and is the control; each of the rest puts a
 * property that cannot be replaced, or a frozen object, in the way of one
 * definition the install makes. */
static void dom_chrome_agent_page_property_cases(void)
{
    /* Which of Chrome's members are there, each told by what is Chrome's
     * about it, so a page's property under the same name does not count. */
    static const char kMembers[] =
        "function members(){var d=Object.getOwnPropertyDescriptor;"
        "function getter(o,k){var x=d(o,k);return !!(x&&x.get&&x.get.name==='get '+k)}"
        "var c=d(window,'chrome'),u=d(window,'NavigatorUAData');"
        "return [getter(Navigator.prototype,'deviceMemory'),getter(Navigator.prototype,'doNotTrack'),"
        "getter(Navigator.prototype,'userAgentData'),!!(c&&c.value&&typeof c.value.loadTimes==='function'),"
        "navigator.plugins.length===5,navigator.mimeTypes.length===2,navigator.pdfViewerEnabled,"
        "!!(u&&typeof u.value==='function'),getter(Screen.prototype,'isExtended'),"
        "String(Array.prototype.push)===" CHROME_V8_PUSH "].join()}";
    static const char kAll[] = "true,true,true,true,true,true,true,true,true,true";
    static const char kNone[] = "false,false,false,false,false,false,false,false,false,false";
    static const struct { const char *holds, *kept; } kCases[] = {
        {"", "true"},
        {"Object.defineProperty(window,'chrome',{value:1});", "window.chrome===1"},
        {"Object.defineProperty(window,'NavigatorUAData',{value:1});", "NavigatorUAData===1"},
        {"Object.defineProperty(Navigator.prototype,'deviceMemory',{value:1});", "navigator.deviceMemory===1"},
        {"Object.defineProperty(Navigator.prototype,'userAgentData',{get:function mine(){return 2}});",
         "navigator.userAgentData===2"},
        {"Object.defineProperty(Screen.prototype,'isExtended',{value:1});", "screen.isExtended===1"},
        {"Object.defineProperty(navigator.plugins,'0',{value:1});", "navigator.plugins[0]===1"},
        {"Object.defineProperty(navigator.mimeTypes,'application/pdf',{value:1});",
         "navigator.mimeTypes['application/pdf']===1"},
        {"Object.freeze(Function.prototype);", "Object.isFrozen(Function.prototype)"},
    };
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) {
        os64_dom_options_t options = os64_dom_default_options();
        options.url = "https://example.test/";
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) return;
        chrome_agent_now(&f, FIREFOX_UA);
        char source[4096];
        snprintf(source, sizeof(source), CHROME_ASSERT "%s%sassert(members()==='%s',members());", kMembers,
                 kCases[i].holds, kNone);
        dom_script(&f, source, "chrome-page-property-held");
        const char *expected = i == 0 ? kAll : kNone;
        for (int set = 0; set < 2; set++) {
            chrome_agent_shown(&f, CHROME_UA, i == 0);
            snprintf(source, sizeof(source), CHROME_ASSERT "%s"
                     "assert(navigator.userAgent==='" CHROME_UA "','the agent');"
                     "assert(members()==='%s','case %zu, set %d: '+members());assert(%s,'the page\\'s own stays');",
                     kMembers, expected, i, set, kCases[i].kept);
            dom_script(&f, source, "chrome-page-property-chrome");
        }
        chrome_agent_now(&f, FIREFOX_UA);
        snprintf(source, sizeof(source), CHROME_ASSERT "%sassert(members()==='%s',members());"
                 "assert(%s,'still the page\\'s');", kMembers, kNone, kCases[i].kept);
        dom_script(&f, source, "chrome-page-property-back");
        fixture_free(&f);
    }
}

/* Every engine allocation of setting the Chrome agent refused in turn.
 * A refusal fails the runtime, so the page runs no more scripts, and what
 * is claimed is the teardown's accounting: whatever the refusal stopped
 * half made is given back, under the fixture's fatal teardown. */
static void dom_chrome_agent_sweep_cases(void)
{
    size_t count = 0;
    for (size_t cut = 0; cut == 0 || cut <= count; cut++) {
        os64_dom_options_t options = os64_dom_default_options();
        options.url = "https://example.test/";
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) return;
        chrome_agent = CHROME_UA;
        os64_js_outcome_t outcome;
        JSContext *ctx = os64_js_context(f.runtime, OS64_JS_ABI_ID, &outcome);
        size_t start = attempts;
        if (cut != 0) cut_arm(&engine_cut, start + cut);
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        cut_disarm(&engine_cut);
        /* None rather than some: the dialect is V8's exactly when every
         * member went in, which a refusal after the members is no bar to. */
        int installed = -1;
        if (ctx != NULL) {
            JSValue global = JS_GetGlobalObject(ctx);
            JSAtom name = JS_NewAtom(ctx, "chrome");
            installed = name == JS_ATOM_NULL ? -1 : JS_HasProperty(ctx, global, name);
            JS_FreeAtom(ctx, name);
            JS_FreeValue(ctx, global);
        }
        check(installed >= 0 && (cut != 0 || installed == 1) &&
              (JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8) == (installed == 1),
              "chrome agent sweep: the error dialect is V8's only when every member went in");
        check(ctx != NULL && chrome_error_members(ctx) == (JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8),
              "chrome agent sweep: Error holds V8's two members exactly under V8's dialect");
        if (cut == 0) {
            count = attempts - start;
            check(count > 0, "chrome agent sweep: setting the agent allocates");
        } else {
            dom_sweeps++;
        }
        fixture_free(&f);
    }
}

/* Which of § 4's states a page sees: 'a' all of Chrome's members under
 * Chrome's agent, userAgentData an instance of the interface shown, 'n'
 * Chrome's agent and none of them, 'o' yonder's own agent and none of
 * them, '?' anything else (printed). The script says it by what it
 * throws. */
static char chrome_agent_state(DomFixture *f)
{
    static const char source[] = CHROME_SIG
        "var s=[sig(),'isExtended' in screen,typeof NavigatorUAData,"
        "typeof NavigatorUAData==='function'&&navigator.userAgentData instanceof NavigatorUAData].join('|'),"
        "own='||20100101|undefined|0|'+" CHROME_ENGINE_PUSH "+'|false|false|undefined|false';"
        "throw Error(s==='" CHROME_UA "|Google Inc.|20030107|object|5|'+" CHROME_V8_PUSH "+'|true|true|function|true'?'state:a':"
        "s==='" CHROME_UA "|Google Inc.|20030107|undefined|0|'+" CHROME_ENGINE_PUSH "+'|false|false|undefined|false'?'state:n':"
        "s.indexOf('Chrome/')<0&&s.slice(-own.length)===own?'state:o':'state:? '+s);";
    os64_js_outcome_t outcome;
    (void)os64_js_run(f->runtime, source, sizeof(source) - 1, "chrome-agent-state", &outcome);
    const char *at = strstr(outcome.message, "state:");
    if (at == NULL || at[6] == '?') fprintf(stderr, "chrome agent state: %s\n", outcome.message);
    return at != NULL ? at[6] : '?';
}

/* Every allocation of the binding's own refused in turn while the Chrome
 * agent is set (CHROME_LIKE.md § 4: the agent that could not be copied,
 * the install that failed part way). The page runs on with all of
 * Chrome's members or none of them, and setting the agent again, with
 * memory to give, puts all of them in place. */
static void dom_chrome_agent_refused_cases(void)
{
    size_t count = 0;
    unsigned none = 0, own = 0, whole = 0, other = 0, retried = 0;
    for (size_t cut = 0; cut == 0 || cut <= count; cut++) {
        os64_dom_options_t options = os64_dom_default_options();
        options.url = "https://example.test/";
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) return;
        chrome_agent = CHROME_UA;
        size_t start = dom_attempts;
        if (cut != 0) cut_arm(&binding_cut, start + cut);
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        cut_disarm(&binding_cut);
        if (cut == 0) count = dom_attempts - start;
        else {
            char state = chrome_agent_state(&f);
            if (state == 'n') none++;
            else if (state == 'o') own++;
            else if (state == 'a') whole++;
            else other++;
            os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
            if (chrome_agent_state(&f) == 'a') retried++;
        }
        fixture_free(&f);
    }
    if (other != 0 || retried != count)
        fprintf(stderr, "chrome agent refused: %zu cuts, none %u, own %u, whole %u, other %u, retried %u\n", count, none,
                own, whole, other, retried);
    check(count > 1 && none > 0 && own > 0, "chrome agent refused: the agent's copy and the install are both refused");
    check(other == 0, "chrome agent refused: all of Chrome's members or none, never some");
    check(retried == count, "chrome agent refused: setting the agent again puts all of them in place");
}

static void dom_chrome_cases(void)
{
    /* Device Memory as Chrome approximates it, from what the host says
     * the machine has: the nearer power of two in GiB, the lower when
     * halfway, between 2 and 32. */
    static const struct { uint64_t bytes; int gib; } kMemory[] = {
        {0, 2},                                   /* not known: the least */
        {(uint64_t)512 << 20, 2},                 /* below the floor */
        {(uint64_t)3 << 30, 2},                   /* halfway between 2 and 4: the lower */
        {((uint64_t)3 << 30) + (1 << 20), 4},     /* past halfway */
        {(uint64_t)6 << 30, 4},                   /* halfway between 4 and 8 */
        {((uint64_t)8 << 30) - (100 << 20), 8},   /* a machine short of 8 GiB */
        {(uint64_t)8 << 30, 8},
        {(uint64_t)24 << 30, 16},                 /* halfway between 16 and 32 */
        {(uint64_t)48 << 30, 32},                 /* halfway between 32 and 64: the lower */
        {((uint64_t)48 << 30) + (1 << 20), 32},   /* nearer 64, held at the ceiling */
        {(uint64_t)256 << 30, 32},                /* far past the ceiling */
    };
    for (size_t i = 0; i < sizeof(kMemory) / sizeof(kMemory[0]); i++) {
        os64_dom_options_t options = os64_dom_default_options();
        options.memory = kMemory[i].bytes;
        DomFixture f = fixture_new(&options);
        if (!fixture_ready(&f)) continue;
        chrome_agent = CHROME_UA;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        char source[256];
        snprintf(source, sizeof(source), CHROME_ASSERT
                 "assert(navigator.deviceMemory===%d,String(navigator.deviceMemory));", kMemory[i].gib);
        dom_script(&f, source, "chrome-device-memory");
        fixture_free(&f);
    }

    os64_dom_options_t options = os64_dom_default_options();
    options.memory = (uint64_t)8 << 30;
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    /* No agent set: none of them. */
    dom_script(&f, CHROME_ASSERT
        "['deviceMemory','doNotTrack'].forEach(function(n){assert(!(n in navigator),n+' with no agent')});"
        "assert(navigator.pdfViewerEnabled===false&&navigator.plugins.length===0,'no PDF viewer with no agent');",
        "chrome-none-unset");
    dom_script(&f, CHROME_ASSERT "assert(!('chrome' in window),'no window.chrome with no agent');", "chrome-none-unset-window");
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT CHROME_GETTER
        "getter('deviceMemory');getter('doNotTrack');"
        "assert(navigator.deviceMemory===8&&navigator.doNotTrack===null,'the values');"
        "assert(Object.keys(Navigator.prototype).indexOf('deviceMemory')>=0,'enumerated');",
        "chrome-members");
    /* HTML's PDF viewer plugins as Chrome 158 lists them (the reference's
     * pluginNames, its counts, and Plugin's and MimeType's prototype
     * members), with the description, file name and MIME types Chromium
     * gives each (dom_plugin_array.cc). */
    dom_script(&f, CHROME_ASSERT
        "var P=navigator.plugins,M=navigator.mimeTypes;"
        "assert(navigator.pdfViewerEnabled===true,'pdfViewerEnabled');"
        "var names=[];for(var i=0;i<P.length;i++)names.push(P[i].name);"
        "assert(P.length===5&&names.join()==='PDF Viewer,Chrome PDF Viewer,Chromium PDF Viewer,"
        "Microsoft Edge PDF Viewer,WebKit built-in PDF',names.join());"
        "assert(M.length===2&&M[0].type==='application/pdf'&&M[1].type==='text/pdf','mimeTypes');"
        "for(var i=0;i<5;i++){var p=P[i];"
        "assert(p.description==='Portable Document Format'&&p.filename==='internal-pdf-viewer'&&p.length===2,'plugin '+i);"
        "assert(p[0].type==='application/pdf'&&p[1].type==='text/pdf'&&p.item(1)===p[1]&&"
        "p.namedItem('application/pdf')===p[0]&&p['text/pdf']===p[1]&&p.item(2)===null&&p.namedItem('x')===null,'its types '+i);"
        "assert(p[0].enabledPlugin===p&&p[1].enabledPlugin===p,'enabledPlugin '+i);"
        "assert(p[0].description==='Portable Document Format'&&p[0].suffixes==='pdf','a type '+i);"
        "assert(P.item(i)===p&&P.namedItem(p.name)===p&&P[p.name]===p,'found '+i);}"
        "assert(M[0]===P[0][0]&&M[1].enabledPlugin===P[0]&&M.namedItem('text/pdf')===M[1]&&M['application/pdf']===M[0],'the first plugin\\'s');"
        "assert(P.item(5)===null&&P.namedItem('nothing')===null&&M.item(2)===null,'past the end');"
        "assert(Object.keys(P).join()==='0,1,2,3,4'&&Object.keys(M).join()==='0,1'&&Object.keys(P[0]).join()==='0,1','indices enumerable');"
        "var d=Object.getOwnPropertyDescriptor(P,'PDF Viewer');"
        "assert(d&&!d.enumerable&&!d.writable&&d.configurable&&d.value===P[0],'a name, not enumerable');"
        "d=Object.getOwnPropertyDescriptor(P,'0');assert(d.enumerable&&!d.writable&&d.configurable,'an index');"
        "var seen=[];for(var q of P)seen.push(q.name);assert(seen.length===5,'iterable');"
        "seen=[];for(var q of P[2])seen.push(q.type);assert(seen.join()==='application/pdf,text/pdf','a plugin iterable');"
        "assert(Object.prototype.toString.call(P[0])==='[object Plugin]'&&"
        "Object.prototype.toString.call(M[0])==='[object MimeType]','tags');"
        "assert(Object.getOwnPropertyNames(Plugin.prototype).sort().join()==="
        "'constructor,description,filename,item,length,name,namedItem','Plugin.prototype');"
        "assert(Object.getOwnPropertyNames(MimeType.prototype).sort().join()==="
        "'constructor,description,enabledPlugin,suffixes,type','MimeType.prototype');"
        "assert(typeof Plugin.prototype[Symbol.iterator]==='function'&&!(Symbol.iterator in MimeType.prototype),'iterators');"
        "var e;try{Object.getOwnPropertyDescriptor(Plugin.prototype,'name').get.call(M[0])}catch(x){e=x.name}"
        "assert(e==='TypeError','a Plugin\\'s getter refuses a MimeType');"
        "e=null;try{new Plugin()}catch(x){e=x.name}assert(e==='TypeError','Illegal constructor');",
        "chrome-plugins");
    /* Setting the same agent again leaves them as they are. */
    dom_script(&f, CHROME_ASSERT "window.kept=Object.getOwnPropertyDescriptor(Navigator.prototype,'deviceMemory').get;"
               "window.uaData=navigator.userAgentData;window.uaInterface=NavigatorUAData;"
               "window.firstPlugin=navigator.plugins[0];",
               "chrome-members-kept");
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT
        "assert(Object.getOwnPropertyDescriptor(Navigator.prototype,'deviceMemory').get===window.kept,'the same');",
        "chrome-members-again");
    static const char *const kOthers[] = {FIREFOX_UA, "yonder/1.0 (os64)",
        "Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15 "
        "(KHTML, like Gecko) Version/26.0 Mobile/15E148 Safari/604.1"};
    /* A plugin's MIME types a page deleted are hung on it again when the
     * agent changes, as the lists' entries are. */
    dom_script(&f, CHROME_ASSERT "var p=navigator.plugins[2];assert(delete p[0]&&delete p['application/pdf']&&"
               "p[0]===undefined&&p.namedItem('application/pdf')!==undefined,'a plugin type deleted');",
               "chrome-plugin-type-deleted");
    for (size_t i = 0; i < sizeof(kOthers) / sizeof(kOthers[0]); i++) {
        chrome_agent = kOthers[i];
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        dom_script(&f, CHROME_ASSERT
            "['deviceMemory','doNotTrack'].forEach(function(n){"
            "assert(!(n in navigator)&&!Navigator.prototype.hasOwnProperty(n),n+' under another agent')});"
            "assert(navigator.pdfViewerEnabled===false&&navigator.plugins.length===0&&navigator.mimeTypes.length===0&&"
            "navigator.plugins[0]===undefined&&!('PDF Viewer' in navigator.plugins)&&navigator.plugins.item(0)===null&&"
            "navigator.mimeTypes.namedItem('application/pdf')===null&&Object.keys(navigator.plugins).length===0,"
            "'no PDF viewer under another agent');"
            "assert(typeof Plugin==='function'&&typeof MimeType==='function','the interfaces stay');"
            "assert(!('chrome' in window),'no window.chrome under another agent');"
            "assert(!('userAgentData' in navigator)&&!('NavigatorUAData' in window),'no userAgentData under another agent');",
            "chrome-none-other");
        chrome_agent = CHROME_UA;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        dom_script(&f, CHROME_ASSERT "assert(navigator.deviceMemory===8&&navigator.plugins.length===5&&"
                   "navigator.plugins[0]===window.firstPlugin&&navigator.mimeTypes[1]===window.firstPlugin[1],"
                   "'back again, the same objects');"
                   "assert(typeof chrome.loadTimes==='function','window.chrome back again');"
                   "assert(navigator.userAgentData===window.uaData&&NavigatorUAData===window.uaInterface,'userAgentData back');"
                   "var p=navigator.plugins[2];assert(p[0]===navigator.plugins[2].namedItem('application/pdf')&&"
                   "p['application/pdf']===p[0]&&p[0].type==='application/pdf','the plugin type hung again');",
                   "chrome-back");
    }
    os64_dom_set_user_agent(f.binding, NULL, NULL);
    dom_script(&f, CHROME_ASSERT "assert(!('deviceMemory' in navigator),'with the agent unset');",
               "chrome-none-unset-again");
    fixture_free(&f);

    /* Without the Modern Web's switch there is no Navigator interface, and
     * none of them. */
    options = os64_dom_default_options();
    options.modern = false;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT "assert(!('deviceMemory' in navigator)&&typeof Plugin==='undefined'&&"
               "!('chrome' in window),'no switch');",
               "chrome-no-switch");
    fixture_free(&f);
    dom_chrome_window_cases();
    dom_chrome_ua_cases();
    dom_chrome_to_string_cases();
    dom_chrome_to_string_held_cases();
    dom_chrome_agent_sweep_cases();
    dom_chrome_agent_refused_cases();
    dom_chrome_agent_change_cases();
    dom_chrome_agent_page_property_cases();
}

#undef CHROME_GETTER
