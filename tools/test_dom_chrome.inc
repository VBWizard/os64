/* THE CHROME AGENT'S OWN MEMBERS (libdom/chrome.c, CHROME_LIKE.md): there
 * under Chrome's agent with the descriptors Chrome 158 gives them (the
 * reference capture's navigatorShape), absent under any other agent, and
 * put in place and taken away as the host sets one agent after another. */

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
    /* No agent set, and yonder's own: none of them. */
    dom_script(&f, CHROME_ASSERT
        "['deviceMemory','doNotTrack'].forEach(function(n){assert(!(n in navigator),n+' with no agent')});",
        "chrome-none-unset");
    chrome_agent = CHROME_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    dom_script(&f, CHROME_ASSERT CHROME_GETTER
        "getter('deviceMemory');getter('doNotTrack');"
        "assert(navigator.deviceMemory===8&&navigator.doNotTrack===null,'the values');"
        "assert(Object.keys(Navigator.prototype).indexOf('deviceMemory')>=0,'enumerated');",
        "chrome-members");
    /* Setting the same agent again leaves them as they are. */
    dom_script(&f, CHROME_ASSERT "window.kept=Object.getOwnPropertyDescriptor(Navigator.prototype,'deviceMemory').get;",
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
            "assert(!(n in navigator)&&!Navigator.prototype.hasOwnProperty(n),n+' under another agent')});",
            "chrome-none-other");
        chrome_agent = CHROME_UA;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        dom_script(&f, CHROME_ASSERT "assert(navigator.deviceMemory===8,'back again');", "chrome-back");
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
    dom_script(&f, CHROME_ASSERT "assert(!('deviceMemory' in navigator),'no switch');", "chrome-no-switch");
    fixture_free(&f);
}

#undef CHROME_ASSERT
#undef CHROME_UA
#undef FIREFOX_UA
#undef CHROME_GETTER
