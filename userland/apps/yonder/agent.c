// agent.c — who yonder says it is (agent.h).

#include "agent.h"
#include "os64/fmt.h"
#include "os64/str.h"

// Each spelled as that browser spells it; a site that checks the number
// more closely can be handed another in the field. Chrome and Firefox as on
// Windows 10 and 11, which both report NT 10.0: their strings and their
// lines are what Chrome 156 and Firefox 158 sent a local listener in
// October 2026, byte for byte, header names in their own case (the W1
// capture files: WIRE.md § 1 as built names each). Chrome's string and its
// client hints follow one number, YONDER_CHROME_MAJOR: the string as Chrome
// 158 on Windows reports itself (CHROME_LIKE.md's reference capture), and
// sec-ch-ua's brand list as Chrome derives it from its major version
// (way_chrome_brand_list), in the lines Chrome 157 sent in November 2026
// (HTTP2.md § 4 H2.5, capture C1). Chrome sends no
// Priority over HTTP/1.1, and asks every cache to revalidate on the
// browser's Reload; Firefox sends a Priority on every request, and its rows
// are the ones it sent for each destination asked (no font was, so a font
// goes without), and adds nothing on a Reload. Safari as on an iPhone, which many sites answer with
// a lighter page: not captured, its string as published in September 2026,
// no client hints (Safari has none), no Priority, and the language list
// MDN's Accept-Language page gives for Chrome and Safari alike. yonder's
// own asks for English as a real browser does, since a server that hears
// no language guesses one. Netscape 4, which the vintage-web sites answer
// as the old browser it is, and Lynx, which some sites answer with a
// text-only version, are costumes, and claim no lines beyond their strings.
//
// THE REST OF THE ASKING, from the same captures (WIRE.md § 2 as built).
// Each browser says `Connection: keep-alive`, and so do yonder's own and
// Safari's, since connections are kept now and the line says so
// (a costume says nothing it did not). Each browser's Accept per
// destination is what it sent, LESS every type yonder cannot decode: JPEG
// XL, AVIF, SVG as a picture, signed exchanges, WebM and Ogg, which it does
// not read at all, and WebP and APNG, whose stills it decodes and whose animations
// it does not — an Accept that names a type invites it, and a server
// that would answer with a working GIF answers an `image/webp` with an
// animated WebP instead (WEBP.md § Accept). Wildcards stay: they are each
// browser's "anything else, less wanted", not a type. A font was not
// asked for (NULL: yonder's own list), and Safari's navigation list is
// MDN's for it, the rest of its own. yonder's asks for a page and anything
// else less: its other destinations' lists are its own, and already name
// only what it decodes. The line ORDER per kind of request is the
// browser's as captured, every line it names where it named it (a line it
// did not send in the captures, a page's own or a Cookie, goes after them
// in libfetch's order); Safari's is not captured, and yonder's is
// libfetch's own. A form's POST has a navigation's row, its own three lines
// (Content-Length, Content-Type, Origin) where the browser puts them (the
// kit's frames-f3/named origin_c1 and origin_f1, Chrome 159 and Firefox).
//
// A FRAME'S NAVIGATION (WAY_DEST_IFRAME) is written in the navigation's
// order, as both browsers write a form's POST into one (the same captures).
// Its Accept and its priority are captured from no browser: it is a
// navigation, so it asks with the navigation's Accept, and its priority is
// one step below the navigation's, since a frame is less urgent than the
// page it sits in.
static const char *const kYonderNavigationAccept = "text/html,application/xhtml+xml,text/*;q=0.9,*/*;q=0.8";
static const char *const kBrowserNavigationAccept =
    "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8";
static const char *const kChromeNavigate =
    "Connection, Content-Length, Cache-Control, sec-ch-ua, sec-ch-ua-mobile, sec-ch-ua-platform, "
    "Upgrade-Insecure-Requests, Content-Type, User-Agent, Origin, Accept, Sec-Fetch-Site, Sec-Fetch-Mode, "
    "Sec-Fetch-User, Sec-Fetch-Dest, Referer, Accept-Encoding, Accept-Language";
// One the browser itself starts (WAY_ORDER_BROWSER): a POST's Content-Type
// after its Origin, over HTTP/1.1 and HTTP/2 alike (the kit's
// frames-f3/named chrome_swap and chrome_swap_more; Chrome 159).
static const char *const kChromeBrowser =
    "Connection, Content-Length, Cache-Control, sec-ch-ua, sec-ch-ua-mobile, sec-ch-ua-platform, "
    "Upgrade-Insecure-Requests, User-Agent, Origin, Content-Type, Accept, Sec-Fetch-Site, Sec-Fetch-Mode, "
    "Sec-Fetch-User, Sec-Fetch-Dest, Referer, Accept-Encoding, Accept-Language";
// A page's own requests, no-cors and cors alike (capture-02..06, -08),
// and a worker's, which carry no hints and keep the rest in these places
// (WORKERS.md § Fetch).
static const char *const kChromeRequest =
    "Connection, Content-Length, sec-ch-ua-platform, User-Agent, sec-ch-ua, sec-ch-ua-mobile, Accept, "
    "Origin, Sec-Fetch-Site, Sec-Fetch-Mode, Sec-Fetch-Dest, Referer, Accept-Encoding, Accept-Language";
// A worker's script (the kit's workers/capture3, Chrome 159): no client
// hints, the User-Agent after the Referer.
static const char *const kChromeWorker =
    "Connection, Accept, Sec-Fetch-Site, Sec-Fetch-Mode, Sec-Fetch-Dest, Referer, User-Agent, "
    "Accept-Encoding, Accept-Language";
static const char *const kChromePreflight =
    "Connection, Accept, Access-Control-Request-Method, Access-Control-Request-Headers, Origin, "
    "User-Agent, Sec-Fetch-Mode, Sec-Fetch-Site, Sec-Fetch-Dest, Referer, Accept-Encoding, Accept-Language";
static const char *const kFirefoxNavigate =
    "User-Agent, Accept, Accept-Language, Accept-Encoding, Content-Type, Content-Length, Origin, Connection, "
    "Referer, Upgrade-Insecure-Requests, Sec-Fetch-Dest, Sec-Fetch-Mode, Sec-Fetch-Site, Sec-Fetch-User, "
    "Priority, Pragma, Cache-Control";
static const char *const kFirefoxNoCors =
    "User-Agent, Accept, Accept-Language, Accept-Encoding, Connection, Referer, Sec-Fetch-Dest, "
    "Sec-Fetch-Mode, Sec-Fetch-Site, Priority, Pragma, Cache-Control";
static const char *const kFirefoxCors =
    "User-Agent, Accept, Accept-Language, Accept-Encoding, Referer, Origin, Connection, Sec-Fetch-Dest, "
    "Sec-Fetch-Mode, Sec-Fetch-Site, Priority, Pragma, Cache-Control, Content-Length";
static const char *const kFirefoxPreflight =
    "User-Agent, Accept, Accept-Language, Accept-Encoding, Access-Control-Request-Method, "
    "Access-Control-Request-Headers, Referer, Origin, Connection, Sec-Fetch-Dest, Sec-Fetch-Mode, "
    "Sec-Fetch-Site, Priority, Pragma, Cache-Control";

// HOW EACH BROWSER SPEAKS HTTP/2 (HTTP2.md § 4 H2.5; captures C1, C2 and
// C3 in the kit's h2cap directory): what its connection says first, the
// weight it gives a request of each destination, and the lines it adds
// there. Chrome 157 states a priority on every request as a chain of
// exclusive dependencies and sends a Priority line over HTTP/2 alone;
// Firefox 158 starts at stream 3, states a flat priority, raises each
// stream's window as it opens it, and says `te: trailers`. A destination
// neither capture asked for (a font, a worker's script) takes the fetch
// row's. yonder's own preset, Safari's and a typed agent say libfetch's
// own greeting; the costumes, whose browsers never spoke HTTP/2, speak
// HTTP/1.1 alone.
static const os64_fetch_h2_t kChromeH2 = {
    .settings = {{1, 65536}, {2, 0}, {4, 6291456}, {6, 262144}},   // table, push, stream window, head list
    .count = 4,
    .window_increment = 15663105,
    .first_stream = 1,
    .priority = OS64_FETCH_H2_PRIORITY_CHAINED,
    .pseudo = "masp",
};
static const os64_fetch_h2_t kFirefoxH2 = {
    .settings = {{1, 65536}, {2, 0}, {4, 131072}, {5, 16384}},     // table, push, stream window, frame size
    .count = 4,
    .window_increment = 12517377,
    .first_stream = 3,
    .stream_increment = 12451840,
    .priority = OS64_FETCH_H2_PRIORITY_FLAT,
    .pseudo = "mpas",
    .te_trailers = true,
};

// Chrome's major version: the one number the Chrome preset's string and
// its client hints follow. A new Chrome is this edit, and the string it
// replaces a line of kRetired.
#define YONDER_CHROME_MAJOR 158
#define YONDER_TEXT(n) #n
#define YONDER_NUMBER(n) YONDER_TEXT(n)

// The Chrome preset's client hints, written from YONDER_CHROME_MAJOR the
// first time a preset or an identity is asked for (chrome_hints), before
// any pointer to them is handed out. s_chrome_hints_state is 0 before,
// 1 while one thread writes them and 2 once they are whole: a second
// thread asking meanwhile waits for 2 rather than reading half of them.
static char s_chrome_hints[160];
static int s_chrome_hints_state;

static const yonder_agent_preset_t kPresets[] = {
    {"yonder", YONDER_AGENT,
     {.language = "en-US,en;q=0.9", .keep_alive = true,
      .accept = {[WAY_DEST_DOCUMENT] = kYonderNavigationAccept, [WAY_DEST_IFRAME] = kYonderNavigationAccept}}},
    {"Chrome on Windows",
     "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
     "Chrome/" YONDER_NUMBER(YONDER_CHROME_MAJOR) ".0.0.0 Safari/537.36",
     {.hints = s_chrome_hints,
      .language = "en-US,en;q=0.9", .fresh_cache_control = "max-age=0", .keep_alive = true,
      .element_origin = true,   // Chrome 159, captured: scripts, modules, sheets, pictures; not media or fetch()
      .poster_cors = true,      // Chrome 159, captured
      .post_origin = true,      // Chrome 159, captured: under no-referrer, and from https to loopback http
      .unload_asks = true,      // Chrome 159, captured: no header, and no unload
      // capture-01 (a navigation), -02 (style), -03 (script), -04 (image),
      // -05 (fetch); a worker's script, workers/capture3; a media
      // element's, Chrome 159.
      .accept = {[WAY_DEST_DOCUMENT] = kBrowserNavigationAccept, [WAY_DEST_IFRAME] = kBrowserNavigationAccept,
                 [WAY_DEST_STYLE] = "text/css,*/*;q=0.1", [WAY_DEST_SCRIPT] = "*/*",
                 [WAY_DEST_IMAGE] = "image/*,*/*;q=0.8", [WAY_DEST_EMPTY] = "*/*", [WAY_DEST_WORKER] = "*/*",
                 [WAY_DEST_AUDIO] = "*/*", [WAY_DEST_VIDEO] = "*/*",
                 [WAY_DEST_ICON] = "image/*,*/*;q=0.8"},
      .order = {[WAY_ORDER_NAVIGATE] = kChromeNavigate, [WAY_ORDER_BROWSER] = kChromeBrowser,
                [WAY_ORDER_NO_CORS] = kChromeRequest,
                [WAY_ORDER_CORS] = kChromeRequest, [WAY_ORDER_PREFLIGHT] = kChromePreflight,
                [WAY_ORDER_WORKER] = kChromeWorker},
      .h2 = &kChromeH2,
      .h2_weight = {[WAY_DEST_DOCUMENT] = 256, [WAY_DEST_STYLE] = 256, [WAY_DEST_SCRIPT] = 220,
                    [WAY_DEST_IMAGE] = 183, [WAY_DEST_EMPTY] = 220, [WAY_DEST_IFRAME] = 220,
                    [WAY_DEST_BEACON] = 110, [WAY_DEST_AUDIO] = 147, [WAY_DEST_VIDEO] = 147,
                    [WAY_DEST_ICON] = 220},
      // A beacon's line and a media element's are Chrome 159's, captured (the
      // second names no urgency, which is u=3's way of saying itself); their
      // weights are the ones Chrome's own steps give (256, 220, 183, 147,
      // 110 for u=0 to 4). A page's icon is a picture's lines with a fetch's
      // priority (PAGE_ICON.md § The request).
      .h2_priority = {[WAY_DEST_DOCUMENT] = "u=0, i", [WAY_DEST_STYLE] = "u=0", [WAY_DEST_SCRIPT] = "u=1",
                      [WAY_DEST_IMAGE] = "u=2, i", [WAY_DEST_EMPTY] = "u=1, i",
                      [WAY_DEST_IFRAME] = "u=1, i", [WAY_DEST_BEACON] = "u=4, i",
                      [WAY_DEST_AUDIO] = "i", [WAY_DEST_VIDEO] = "i",
                      [WAY_DEST_ICON] = "u=1, i"}}},
    {"Firefox on Windows",
     "Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:158.0) Gecko/20100101 Firefox/158.0",
     {.language = "en-US,en;q=0.9", .keep_alive = true,
      .priority = {[WAY_DEST_DOCUMENT] = "u=0, i", [WAY_DEST_STYLE] = "u=2", [WAY_DEST_SCRIPT] = "u=2",
                   [WAY_DEST_IMAGE] = "u=5, i", [WAY_DEST_EMPTY] = "u=4", [WAY_DEST_IFRAME] = "u=1, i",
                   [WAY_DEST_ICON] = "u=6",
                   // Firefox 161, captured:
                   [WAY_DEST_BEACON] = "u=6", [WAY_DEST_AUDIO] = "u=4", [WAY_DEST_VIDEO] = "u=4"},
      // run1-overwritten/capture-09 (a navigation), -02 (style), -03
      // (script), -04 (image), -05 (fetch); a media element's, Firefox 161
      // (less WebM and Ogg).
      .accept = {[WAY_DEST_DOCUMENT] = kBrowserNavigationAccept, [WAY_DEST_IFRAME] = kBrowserNavigationAccept,
                 [WAY_DEST_STYLE] = "text/css,*/*;q=0.1", [WAY_DEST_SCRIPT] = "*/*",
                 [WAY_DEST_IMAGE] = "image/png,image/*;q=0.8,*/*;q=0.5", [WAY_DEST_EMPTY] = "*/*",
                 [WAY_DEST_AUDIO] = "audio/wav,audio/*;q=0.9,video/*;q=0.6,*/*;q=0.5",
                 [WAY_DEST_VIDEO] = "video/*;q=0.9,audio/*;q=0.6,*/*;q=0.5",
                 [WAY_DEST_ICON] = "image/png,image/*;q=0.8,*/*;q=0.5"},
      .order = {[WAY_ORDER_NAVIGATE] = kFirefoxNavigate, [WAY_ORDER_NO_CORS] = kFirefoxNoCors,
                [WAY_ORDER_CORS] = kFirefoxCors, [WAY_ORDER_PREFLIGHT] = kFirefoxPreflight},
      .h2 = &kFirefoxH2,
      .h2_weight = {[WAY_DEST_DOCUMENT] = 42, [WAY_DEST_STYLE] = 22, [WAY_DEST_SCRIPT] = 22,
                    [WAY_DEST_IMAGE] = 12, [WAY_DEST_EMPTY] = 22, [WAY_DEST_IFRAME] = 22,
                    [WAY_DEST_ICON] = 12}}},
    {"Safari on iPhone",
     "Mozilla/5.0 (iPhone; CPU iPhone OS 18_6 like Mac OS X) AppleWebKit/605.1.15 "
     "(KHTML, like Gecko) Version/26.0 Mobile/15E148 Safari/604.1",
     {.language = "en-US,en;q=0.9", .keep_alive = true,
      .accept = {[WAY_DEST_DOCUMENT] = kBrowserNavigationAccept, [WAY_DEST_IFRAME] = kBrowserNavigationAccept}}},
    {"Netscape 4 on Windows 98", "Mozilla/4.08 [en] (Win98; U)", {.http1 = true}},
    {"Lynx", "Lynx/2.9.2 libwww-FM/2.14 SSL-MM/1.4.1 OpenSSL/3.0.13", {.http1 = true}},
};

// A preset's string as an earlier yonder spelled it, and the preset it is
// now: a person who saved "Chrome on Windows" saved its string, which
// would otherwise read as one typed, with none of the preset's lines.
static const struct {
    const char *agent;
    const char *now;                // the preset's name
} kRetired[] = {
    {"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
     "Chrome/154.0.0.0 Safari/537.36", "Chrome on Windows"},
    {"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
     "Chrome/156.0.0.0 Safari/537.36", "Chrome on Windows"},
    {"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
     "Chrome/157.0.0.0 Safari/537.36", "Chrome on Windows"},
    {"Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:156.0) Gecko/20100101 Firefox/156.0",
     "Firefox on Windows"},
};

static void chrome_hints(void)
{
    int expected = 0;
    if (!__atomic_compare_exchange_n(&s_chrome_hints_state, &expected, 1, false, __ATOMIC_ACQUIRE,
                                      __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&s_chrome_hints_state, __ATOMIC_ACQUIRE) != 2)
            ;
        return;
    }
    char brands[96];
    way_chrome_brand_list(YONDER_CHROME_MAJOR, brands, sizeof(brands));
    os64_snprintf(s_chrome_hints, sizeof(s_chrome_hints),
                  "sec-ch-ua: %s\r\nsec-ch-ua-mobile: ?0\r\nsec-ch-ua-platform: \"Windows\"\r\n", brands);
    __atomic_store_n(&s_chrome_hints_state, 2, __ATOMIC_RELEASE);
}

size_t yonder_agent_npresets(void)
{
    return sizeof(kPresets) / sizeof(kPresets[0]);
}

const yonder_agent_preset_t *yonder_agent_preset(size_t i)
{
    chrome_hints();
    return i < yonder_agent_npresets() ? &kPresets[i] : NULL;
}

bool yonder_agent_valid(const char *agent)
{
    if (agent == NULL || agent[0] == ' ' || agent[0] == '\0')
        return false;
    size_t n = 0;
    for (; agent[n] != '\0'; n++)
        if (agent[n] < 0x20 || agent[n] > 0x7e || agent[n] == '#')
            return false;
    return n < YONDER_AGENT_MAX && agent[n - 1] != ' ';
}

const char *yonder_agent_name(const char *agent)
{
    for (size_t i = 0; agent != NULL && i < yonder_agent_npresets(); i++)
        if (os64_streq(agent, kPresets[i].agent))
            return kPresets[i].name;
    return NULL;
}

const char *yonder_agent_current(const char *agent)
{
    for (size_t i = 0; agent != NULL && i < sizeof(kRetired) / sizeof(kRetired[0]); i++)
        if (os64_streq(agent, kRetired[i].agent))
            for (size_t j = 0; j < yonder_agent_npresets(); j++)
                if (os64_streq(kPresets[j].name, kRetired[i].now))
                    return kPresets[j].agent;
    return agent;
}

const way_identity_t *yonder_agent_identity(const char *agent)
{
    chrome_hints();
    for (size_t i = 0; agent != NULL && i < yonder_agent_npresets(); i++)
        if (os64_streq(agent, kPresets[i].agent))
            return &kPresets[i].identity;
    return NULL;
}
