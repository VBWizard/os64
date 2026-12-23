/* THE NAMES AND LENGTHS OF WHAT LIBDOM INSTALLS (WebIDL § 3.7; CHROME_LIKE.md
 * § 5, CL.6): a sweep over every function a page can reach from the global
 * (its own members, each interface's prototype and statics, and the objects
 * it holds), failing on a function whose `name` is not WebIDL's: an
 * operation's identifier, "get x" and "set x" for an attribute's accessors,
 * an interface object's own. Lengths are compared with Chrome's where
 * both have the member: the reference capture's (Chrome 158 on Windows),
 * and Chrome for Testing 159's for the members whose lengths libdom had
 * wrong when it was swept (CHROME_LIKE.md § 5, CL.6). Run on a
 * secure page, under no agent and under Chrome's, so every member a switch
 * or an agent adds is swept too. The agent is test_dom_chrome.inc's, which
 * this file follows. */

/* What the sweep passes over: ECMAScript's own globals, which the engine
 * names (some, as the language says, with another member's name or none)
 * and libdom does not make, and window.chrome, which is no WebIDL object
 * and whose loadTimes and csi Chrome leaves unnamed (chrome.c). */
#define NAMES_ES \
    "var ES=new Set(['chrome','Object','Function','Array','Number','parseFloat','parseInt','Infinity','NaN','undefined'," \
    "'Boolean','String','Symbol','Date','Promise','RegExp','Error','AggregateError','EvalError','RangeError'," \
    "'ReferenceError','SyntaxError','TypeError','URIError','SuppressedError','globalThis','JSON','Math','Intl'," \
    "'ArrayBuffer','SharedArrayBuffer','Atomics','Uint8Array','Int8Array','Uint16Array','Int16Array','Uint32Array'," \
    "'Int32Array','Float16Array','Float32Array','Float64Array','Uint8ClampedArray','BigUint64Array','BigInt64Array'," \
    "'DataView','Map','BigInt','Set','WeakMap','WeakSet','Proxy','Reflect','FinalizationRegistry','WeakRef'," \
    "'decodeURI','decodeURIComponent','encodeURI','encodeURIComponent','escape','unescape','eval','isFinite'," \
    "'isNaN','Iterator','DisposableStack','AsyncDisposableStack']);"

/* The script's sweep: `bad` collects every misnamed function, `lengths`
 * every length that differs from WANT's ("where.member": length). A global
 * whose value is another's interface object under a second name (WebIDL's
 * legacy window aliases and factory functions) keeps that interface's or
 * its own name, as Chrome's does. */
#define NAMES_SWEEP \
    "var bad=[],lengths=[],seen=new Set();" \
    "function fn(f,want,where){if(typeof f!=='function')return;" \
    "if(f.name!==want)bad.push(where+' is named '+JSON.stringify(f.name));" \
    "if(Object.prototype.hasOwnProperty.call(WANT,where)&&f.length!==WANT[where])" \
    "lengths.push(where+' has length '+f.length+', not '+WANT[where]);}" \
    "function members(o,where){if(o===null||(typeof o!=='object'&&typeof o!=='function')||seen.has(o))return;" \
    "seen.add(o);Object.getOwnPropertyNames(o).forEach(function(k){" \
    "if(k==='constructor'||(typeof o==='function'&&(k==='prototype'||k==='length'||k==='name')))return;" \
    "var d=Object.getOwnPropertyDescriptor(o,k);if(!d)return;" \
    "if('value' in d)fn(d.value,k,where+'.'+k);else{fn(d.get,'get '+k,where+'.'+k+' getter');" \
    "fn(d.set,'set '+k,where+'.'+k+' setter');}});}" \
    "seen.add(window);seen.add(Object.prototype);seen.add(Function.prototype);" \
    "Object.getOwnPropertyNames(window).forEach(function(k){if(ES.has(k))return;" \
    "var d=Object.getOwnPropertyDescriptor(window,k);if(!d)return;if(!('value' in d)){fn(d.get,'get '+k,'window.'+k+' getter');fn(d.set,'set '+k,'window.'+k+' setter');return;}" \
    "var v=d.value;if(typeof v==='function'){if(!(v.name===k||(v.prototype&&window[v.name]===v)))fn(v,k,'window.'+k);" \
    "else if(Object.prototype.hasOwnProperty.call(WANT,'window.'+k))fn(v,v.name,'window.'+k);" \
    "if(seen.has(v))return;members(v,k);if(v.prototype)members(v.prototype,k+'.prototype');}" \
    "else if(v!==window&&v!==null&&typeof v==='object'){members(v,'window.'+k);" \
    "var p=Object.getPrototypeOf(v);if(p&&p!==Object.prototype)members(p,k+' prototype');}});" \
    "for(var p=Object.getPrototypeOf(window);p&&p!==Object.prototype;p=Object.getPrototypeOf(p))" \
    "members(p,'window prototype');" \
    "members(document,'document');" \
    "for(var q=Object.getPrototypeOf(document);q&&q!==Object.prototype;q=Object.getPrototypeOf(q))" \
    "members(q,'document prototype');"

/* Chrome's lengths for what libdom makes: the reference's Navigator
 * members (navigatorShape.members) and printed functions (fnPrint), then
 * Chrome 159's for the rest. */
#define NAMES_WANT \
    "var WANT={'Navigator.prototype.getGamepads':0,'Navigator.prototype.javaEnabled':0," \
    "'Navigator.prototype.sendBeacon':1,'Navigator.prototype.vibrate':1,'Navigator.prototype.canShare':0," \
    "'Navigator.prototype.share':0,'Navigator.prototype.clearAppBadge':0,'Navigator.prototype.getBattery':0," \
    "'Navigator.prototype.getUserMedia':3,'Navigator.prototype.requestMIDIAccess':0," \
    "'Navigator.prototype.requestMediaKeySystemAccess':2,'Navigator.prototype.setAppBadge':0," \
    "'Navigator.prototype.webkitGetUserMedia':3,'Navigator.prototype.getInstalledRelatedApps':0," \
    "'Navigator.prototype.install':0,'Navigator.prototype.registerProtocolHandler':2," \
    "'Navigator.prototype.unregisterProtocolHandler':2," \
    "'window.setTimeout':1,'window.fetch':1,'Document.prototype.createElement':1,'window.Navigator':0," \
    "'window.HTMLElement':0," \
    "'window.setInterval':1,'window.clearTimeout':0,'window.clearInterval':0,'window.alert':0," \
    "'window.confirm':0,'window.prompt':0,'window.Image':0,'window.Event':1,'Document.prototype.write':0," \
    "'Document.prototype.writeln':0,'Document.prototype.captureEvents':0,'Document.prototype.releaseEvents':0," \
    "'Event.prototype.initEvent':1,'CanvasRenderingContext2D.prototype.createImageData':1};" \
    "Object.getOwnPropertyNames(Navigator.prototype).forEach(function(k){var d=Object.getOwnPropertyDescriptor(Navigator.prototype,k);" \
    "if(d.get)WANT['Navigator.prototype.'+k+' getter']=0;});"

static void dom_names_sweep(const char *agent, const char *name)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "https://example.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    if (agent != NULL) {
        chrome_agent = agent;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    }
    dom_script(&f, "(function(){" NAMES_ES NAMES_WANT NAMES_SWEEP "window.namesReport=bad.concat(lengths);"
               "if(seen.size<400)throw Error('the sweep saw only '+seen.size+' objects');})();",
               name);
    /* What it found, a few at a time, as an error message holds only so
     * much; a sweep that found nothing passes the first time. */
    for (int batch = 0; batch < 100; batch++)
        if (dom_script(&f, "var r=namesReport.splice(0,3);if(r.length)throw Error(r.join(' | '));", name)) break;
    fixture_free(&f);
}

static void dom_names_cases(void)
{
    dom_names_sweep(NULL, "names-no-agent");
    dom_names_sweep(CHROME_UA, "names-chrome-agent");
}

#undef NAMES_ES
#undef NAMES_SWEEP
#undef NAMES_WANT
#undef CHROME_UA
