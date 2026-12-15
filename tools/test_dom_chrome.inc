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
        {(uint64_t)48 << 30, 32},                 /* halfway between 32 and 64, held at the ceiling */
        {(uint64_t)256 << 30, 32},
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
               "window.firstPlugin=navigator.plugins[0];",
               "chrome-members-kept");
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT
        "assert(Object.getOwnPropertyDescriptor(Navigator.prototype,'deviceMemory').get===window.kept,'the same');",
        "chrome-members-again");
    static const char *const kOthers[] = {FIREFOX_UA, "yonder/1.0 (os64)",
        "Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15 "
        "(KHTML, like Gecko) Version/26.0 Mobile/15E148 Safari/604.1"};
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
            "assert(typeof Plugin==='function'&&typeof MimeType==='function','the interfaces stay');",
            "chrome-none-other");
        chrome_agent = CHROME_UA;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        dom_script(&f, CHROME_ASSERT "assert(navigator.deviceMemory===8&&navigator.plugins.length===5&&"
                   "navigator.plugins[0]===window.firstPlugin&&navigator.mimeTypes[1]===window.firstPlugin[1],"
                   "'back again, the same objects');", "chrome-back");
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
    dom_script(&f, CHROME_ASSERT "assert(!('deviceMemory' in navigator)&&typeof Plugin==='undefined','no switch');",
               "chrome-no-switch");
    fixture_free(&f);
}

#undef CHROME_ASSERT
#undef CHROME_UA
#undef FIREFOX_UA
#undef CHROME_GETTER
