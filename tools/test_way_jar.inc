// The cookie jar and the Referer policy (way/jar.h, YONDER.md § Y3b):
// RFC 6265's dates, attributes, matching and order, the 6265bis rules the
// browsers ship, the limits, and what a hop is sent. Each expected epoch
// was worked out with a calendar, and the famous one is RFC 6265's own
// example date.

static int64_t date_of(const char *text)
{
    int64_t when = -1;
    return way_cookie_date(text, strlen(text), &when) ? when : -1;
}

static void cookie_dates(void)
{
    // 1994-11-06 08:49:37 UTC, in the three spellings HTTP has had.
    expect("date: RFC 1123", date_of("Sun, 06 Nov 1994 08:49:37 GMT") == 784111777, NULL);
    expect("date: RFC 850, a two-digit year",
           date_of("Sunday, 06-Nov-94 08:49:37 GMT") == 784111777, NULL);
    expect("date: asctime", date_of("Sun Nov  6 08:49:37 1994") == 784111777, NULL);
    expect("date: no weekday, lowercase month", date_of("06 nov 1994 08:49:37") == 784111777, NULL);
    expect("date: the epoch", date_of("Thu, 01 Jan 1970 00:00:00 GMT") == 0, NULL);
    expect("date: 2038 is not the end", date_of("Fri, 01 Jan 2038 00:00:00 GMT") == 2145916800,
           NULL);
    expect("date: a leap day", date_of("29 Feb 2024 12:00:00") == 1709208000, NULL);
    expect("date: 69 is 2069", date_of("01 Jan 69 00:00:00") == 3124224000LL, NULL);
    expect("date: no such day", date_of("30 Feb 2020 10:00:00") < 0, NULL);
    expect("date: not a leap year", date_of("29 Feb 2023 10:00:00") < 0, NULL);
    expect("date: before 1601", date_of("31 Dec 1600 00:00:00") < 0, NULL);
    expect("date: no time", date_of("Sun, 06 Nov 1994") < 0, NULL);
    expect("date: an hour past 23", date_of("06 Nov 1994 24:00:00") < 0, NULL);
    expect("date: nonsense", date_of("tomorrow") < 0, NULL);
    expect("date: empty", date_of("") < 0, NULL);
}

static os64_url_t url_of(const char *text)
{
    os64_url_t u;
    memset(&u, 0, sizeof(u));
    if (os64_url_parse(text, &u) != OS64_URL_OK)
        expect("test address parses", false, text);
    return u;
}

static void hear(way_jar_t *jar, const char *from, bool encrypted, const char *line, int64_t now)
{
    os64_url_t u = url_of(from);
    way_jar_hear(jar, &u, encrypted, line, strlen(line), now);
}

// What a request to `to` sends, in a buffer that stays valid until the
// next call.
static const char *sent(way_jar_t *jar, const char *to, bool encrypted, int64_t now)
{
    static char out[4096];
    os64_url_t u = url_of(to);
    way_jar_cookies(jar, &u, encrypted, now, out, sizeof(out), NULL);
    return out;
}

static void jar_expect(const char *name, way_jar_t *jar, const char *to, bool encrypted,
                       int64_t now, const char *want)
{
    const char *got = sent(jar, to, encrypted, now);
    expect(name, strcmp(got, want) == 0, got);
}

static void cookie_scope(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "http://h.test/x/y", false, "a=1", 100);
    jar_expect("scope: the directory it was set from", jar, "http://h.test/x/z", false, 100, "a=1");
    jar_expect("scope: not above it", jar, "http://h.test/", false, 100, "");
    jar_expect("scope: not a sibling spelled alike", jar, "http://h.test/xy", false, 100, "");
    jar_expect("scope: the directory itself", jar, "http://h.test/x", false, 100, "a=1");
    jar_expect("scope: a query is not a path", jar, "http://h.test/x?p=/", false, 100, "a=1");
    jar_expect("scope: not another host", jar, "http://other.test/x/z", false, 100, "");
    jar_expect("scope: host-only, not a subdomain", jar, "http://a.h.test/x/z", false, 100, "");
    hear(jar, "http://h.test/deep/er/page?next=/a/b", false, "q=1", 100);
    jar_expect("scope: the default path ignores the query", jar, "http://h.test/deep/er/x", false,
               100, "q=1");
    way_jar_free(jar);

    jar = way_jar_new();
    hear(jar, "http://www.example.com/", false, "d=1; Domain=.Example.COM; Path=/", 100);
    jar_expect("domain: the domain itself", jar, "http://example.com/", false, 100, "d=1");
    jar_expect("domain: a subdomain", jar, "http://a.b.example.com/p", false, 100, "d=1");
    jar_expect("domain: not a name that merely ends alike", jar, "http://badexample.com/", false,
               100, "");
    hear(jar, "http://www.example.com/", false, "o=1; Domain=other.com; Path=/", 100);
    hear(jar, "http://www.example.com/", false, "t=1; Domain=com; Path=/", 100);
    hear(jar, "http://www.example.com/", false, "s=1; Domain=sub.www.example.com; Path=/", 100);
    expect("domain: another domain, a bare suffix, a narrower name are refused",
           way_jar_count(jar) == 1, NULL);
    hear(jar, "http://localhost/", false, "l=1; Domain=localhost; Path=/", 100);
    jar_expect("domain: a single label that is the host itself", jar, "http://localhost/", false,
               100, "l=1");
    jar_expect("domain: ...is kept host-only (an unlisted ending is a suffix)", jar,
               "http://a.localhost/", false, 100, "");
    hear(jar, "http://10.0.2.2/", false, "i=1; Domain=0.2.2; Path=/", 100);
    hear(jar, "http://10.0.2.2/", false, "j=1; Domain=10.0.2.2; Path=/", 100);
    jar_expect("domain: an address takes only itself", jar, "http://10.0.2.2/", false, 100, "j=1");
    way_jar_free(jar);
}

// RFC 6265 § 5.3 step 5: a Domain that is a public suffix (way/suffix.h)
// is ignored with its cookie, unless it is the setting host, whose cookie
// it then is alone. The private suffix, the wildcard rule and its exception
// are the pinned list's (test_way_host.sh writes jar_suffixes.inc).
#include "jar_suffixes.inc"

static void cookie_suffixes(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "https://www.example.co.uk/", true, "i=1; Domain=co.uk; Path=/", 100);
    hear(jar, "https://c." JAR_PRIVATE_SUFFIX "/", true, "p=1; Domain=" JAR_PRIVATE_SUFFIX "; Path=/", 100);
    hear(jar, "https://www.zz-a." JAR_WILDCARD_BASE "/", true,
         "w=1; Domain=zz-a." JAR_WILDCARD_BASE "; Path=/", 100);
    hear(jar, "https://www.a.test/", true, "u=1; Domain=test; Path=/", 100);
    hear(jar, "https://www.example.co.uk/", true, "j=1; Domain=.CO.UK; Path=/", 100);
    expect("suffix: a listed suffix of two labels, a private one, one a wildcard makes, an unlisted "
           "ending, each from a host under it, are ignored",
           way_jar_count(jar) == 0, NULL);
    jar_expect("suffix: nothing reaches another site under co.uk", jar, "https://other.co.uk/", true, 100, "");
    jar_expect("suffix: nor the host that set it", jar, "https://www.example.co.uk/", true, 100, "");
    way_jar_free(jar);

    jar = way_jar_new();
    hear(jar, "https://co.uk/", true, "h=1; Domain=co.uk; Path=/", 100);
    hear(jar, "https://" JAR_PRIVATE_SUFFIX "/", true, "q=1; Domain=" JAR_PRIVATE_SUFFIX "; Path=/", 100);
    jar_expect("suffix: one that IS the host is kept", jar, "https://co.uk/", true, 100, "h=1");
    jar_expect("suffix: ...host-only", jar, "https://example.co.uk/", true, 100, "");
    jar_expect("suffix: a private one that is the host, kept", jar, "https://" JAR_PRIVATE_SUFFIX "/", true, 100,
               "q=1");
    jar_expect("suffix: ...host-only", jar, "https://c." JAR_PRIVATE_SUFFIX "/", true, 100, "");
    // Host-only: set again without a Domain, it is the same cookie.
    hear(jar, "https://co.uk/", true, "h=2; Path=/", 101);
    expect("suffix: and is the cookie a Set-Cookie without a Domain replaces", way_jar_count(jar) == 2, NULL);
    jar_expect("suffix: ...with its value", jar, "https://co.uk/", true, 101, "h=2");
    hear(jar, "https://co.uk/", true, "__Host-k=1; Secure; Path=/; Domain=co.uk", 101);
    expect("suffix: a __Host- cookie with a Domain is refused, though step 5 makes it host-only",
           way_jar_count(jar) == 2, NULL);
    way_jar_free(jar);

    jar = way_jar_new();
    hear(jar, "https://www.example.co.uk/", true, "r=1; Domain=example.co.uk; Path=/", 100);
    hear(jar, "https://www.c." JAR_PRIVATE_SUFFIX "/", true, "s=1; Domain=c." JAR_PRIVATE_SUFFIX "; Path=/", 100);
    hear(jar, "https://a." JAR_EXCEPTION "/", true, "e=1; Domain=" JAR_EXCEPTION "; Path=/", 100);
    hear(jar, "https://www.y.zz-a." JAR_WILDCARD_BASE "/", true,
         "v=1; Domain=y.zz-a." JAR_WILDCARD_BASE "; Path=/", 100);
    hear(jar, "https://www.a.test/", true, "t=1; Domain=a.test; Path=/", 100);
    jar_expect("suffix: a registrable domain from a subdomain reaches a sibling", jar, "https://shop.example.co.uk/",
               true, 100, "r=1");
    jar_expect("suffix: ...and the domain itself", jar, "https://example.co.uk/", true, 100, "r=1");
    jar_expect("suffix: ...not another site under its suffix", jar, "https://other.co.uk/", true, 100, "");
    jar_expect("suffix: a private suffix's customer, its sibling", jar, "https://api.c." JAR_PRIVATE_SUFFIX "/",
               true, 100, "s=1");
    jar_expect("suffix: ...not another customer", jar, "https://d." JAR_PRIVATE_SUFFIX "/", true, 100, "");
    jar_expect("suffix: an exception's name is registrable", jar, "https://b." JAR_EXCEPTION "/", true, 100,
               "e=1");
    jar_expect("suffix: a name under a wildcard's suffix is registrable", jar,
               "https://api.y.zz-a." JAR_WILDCARD_BASE "/", true, 100, "v=1");
    jar_expect("suffix: ...not its neighbour under the wildcard", jar, "https://x.zz-a." JAR_WILDCARD_BASE "/",
               true, 100, "");
    jar_expect("suffix: an unlisted ending's name is registrable", jar, "https://b.a.test/", true, 100, "t=1");
    way_jar_free(jar);
}

static void cookie_security(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "http://s.test/", false, "s=1; Secure; Path=/", 100);
    expect("secure: not set over the clear", way_jar_count(jar) == 0, NULL);
    hear(jar, "https://s.test/", true, "s=1; Secure; Path=/", 100);
    jar_expect("secure: sent encrypted", jar, "https://s.test/", true, 100, "s=1");
    jar_expect("secure: never in the clear", jar, "http://s.test/", false, 100, "");
    hear(jar, "http://s.test/", false, "s=2; Path=/", 100);
    jar_expect("secure: the clear cannot shadow it", jar, "https://s.test/", true, 100, "s=1");
    hear(jar, "https://s.test/", true, "s=3; Path=/", 100);
    jar_expect("secure: an encrypted reply replaces it", jar, "http://s.test/", false, 100, "s=3");
    hear(jar, "https://s.test/", true, "__Secure-a=1; Path=/", 100);
    hear(jar, "https://s.test/", true, "__secure-b=1; Secure; Path=/", 100);
    hear(jar, "https://s.test/", true, "__Host-c=1; Secure; Path=/; Domain=s.test", 100);
    hear(jar, "https://s.test/", true, "__Host-d=1; Secure; Path=/x", 100);
    hear(jar, "https://s.test/", true, "__Host-e=1; Secure; Path=/", 100);
    jar_expect("prefixes: held to their promises, whatever their case", jar, "https://s.test/",
               true, 100, "s=3; __secure-b=1; __Host-e=1");
    way_jar_free(jar);
}

static void cookie_lifetimes(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "http://e.test/", false, "m=1; Max-Age=10", 1000);
    jar_expect("max-age: alive before", jar, "http://e.test/", false, 1009, "m=1");
    jar_expect("max-age: gone after", jar, "http://e.test/", false, 1010, "");
    expect("max-age: gone from the jar", way_jar_count(jar) == 0, NULL);

    hear(jar, "http://e.test/", false, "x=1; Expires=Thu, 01 Jan 1970 00:00:10 GMT; Max-Age=100",
         1000);
    jar_expect("max-age: outranks expires", jar, "http://e.test/", false, 1050, "x=1");
    hear(jar, "http://e.test/", false, "x=gone; Max-Age=0", 1060);
    jar_expect("max-age: zero deletes its namesake", jar, "http://e.test/", false, 1060, "");
    hear(jar, "http://e.test/", false, "y=1", 1000);
    hear(jar, "http://e.test/", false, "y=2; Expires=Thu, 01 Jan 1970 00:00:10 GMT", 1000);
    jar_expect("expires: a date passed deletes its namesake", jar, "http://e.test/", false, 1001,
               "");
    hear(jar, "http://e.test/", false, "z=1; Expires=someday", 1000);
    jar_expect("expires: an unreadable date is a session cookie", jar, "http://e.test/", false,
               INT64_MAX - 1, "z=1");
    hear(jar, "http://e.test/", false, "n=1; Max-Age=soon", 1000);
    hear(jar, "http://e.test/", false, "k=1; Max-Age=-5", 1000);
    jar_expect("max-age: not a number is ignored, a negative is gone", jar, "http://e.test/", false,
               1001, "z=1; n=1");
    way_jar_free(jar);

    jar = way_jar_new();
    hear(jar, "http://r.test/", false, "r=1", 10);
    hear(jar, "http://r.test/", false, "r=2", 20);
    jar_expect("replace: one cookie, the newer value", jar, "http://r.test/", false, 30, "r=2");
    expect("replace: counted once", way_jar_count(jar) == 1, NULL);
    hear(jar, "http://r.test/", false, "r=3; Path=/", 25);
    hear(jar, "http://r.test/a/", false, "r=4; Path=/a", 26);
    jar_expect("replace: the same path spelled is the same cookie; another is another, first",
               jar, "http://r.test/a/b", false, 30, "r=4; r=3");
    way_jar_free(jar);
}

static void cookie_text(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "http://t.test/", false, "  spaced  =  out  ; Path = / ", 1);
    hear(jar, "http://t.test/", false, "justavalue", 2);
    hear(jar, "http://t.test/", false, "=", 3);
    hear(jar, "http://t.test/", false, "", 3);
    hear(jar, "http://t.test/", false, "bad=a\x01z", 3);
    hear(jar, "http://t.test/", false, "tab=a\tb", 4);
    hear(jar, "http://t.test/", false, "UPPER=1; PATH=/; SECURE; HttpOnly; SameSite=Strict", 5);
    jar_expect("text: trimmed, nameless, controls refused, tab kept, attributes any case", jar,
               "http://t.test/", false, 10, "spaced=out; justavalue; tab=a\tb");
    jar_expect("text: SECURE in capitals is still secure", jar, "https://t.test/", true, 10,
               "spaced=out; justavalue; tab=a\tb");
    way_jar_free(jar);

    jar = way_jar_new();
    char big[WAY_COOKIE_BYTES_MAX + 8];
    memset(big, 'v', sizeof(big) - 1);
    big[0] = 'b';
    big[1] = '=';
    big[sizeof(big) - 1] = '\0';
    hear(jar, "http://t.test/", false, big, 1);
    big[WAY_COOKIE_BYTES_MAX + 1] = '\0';     // "b=" and 4095 v's: 4096 of name and value
    hear(jar, "http://t.test/", false, big, 1);
    expect("text: past 4096 bytes refused, at it kept", way_jar_count(jar) == 1, NULL);
    way_jar_free(jar);
}

static void cookie_order_and_room(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "http://o.test/", false, "a=1; Path=/", 1);
    hear(jar, "http://o.test/", false, "b=2; Path=/x", 2);
    hear(jar, "http://o.test/", false, "c=3; Path=/", 3);
    hear(jar, "http://o.test/", false, "d=4; Path=/x/y", 4);
    jar_expect("order: longest path first, then oldest", jar, "http://o.test/x/y/z", false, 5,
               "d=4; b=2; a=1; c=3");
    char out[14];
    int32_t left = -1;
    os64_url_t u = url_of("http://o.test/x/y/z");
    size_t n = way_jar_cookies(jar, &u, false, 5, out, sizeof(out), &left);
    // Not all fit: the newest that do (d, c, b), whole, in the RFC's order;
    // the oldest, a, is the one left out.
    expect("room: whole cookies only, the newest, and a count of the rest",
           n == 13 && strcmp(out, "d=4; b=2; c=3") == 0 && left == 1, out);

    char lines[256];
    int32_t off = way_hop_headers(jar, "http://o.test/page", &u, false, 5, lines, sizeof(lines));
    expect("hop: a Cookie line, then a Referer", off == 0 && strcmp(lines,
           "Cookie: d=4; b=2; a=1; c=3\r\nReferer: http://o.test/page\r\n") == 0, lines);
    off = way_hop_headers(jar, "http://o.test/page", &u, false, 5, lines, 40);
    expect("hop: the cookies first, the Referer left off when it will not fit",
           off == 0 && strcmp(lines, "Cookie: d=4; b=2; a=1; c=3\r\n") == 0, lines);
    off = way_hop_headers(jar, NULL, &u, false, 5, lines, 20);
    expect("hop: cookies that will not fit are left off whole, the oldest first",
           off == 2 && strcmp(lines, "Cookie: d=4; c=3\r\n") == 0, lines);
    u = url_of("http://nothing.test/");
    off = way_hop_headers(jar, "", &u, false, 5, lines, sizeof(lines));
    expect("hop: nothing to send is nothing", off == 0 && lines[0] == '\0', lines);
    way_jar_free(jar);

    jar = way_jar_new();
    char line[32];
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN + 1; i++) {
        snprintf(line, sizeof(line), "c%d=1", i);
        hear(jar, "http://many.test/", false, line, i);
    }
    const char *all = sent(jar, "http://many.test/", false, 1000);
    expect("limits: past 180 in a domain the oldest goes",
           way_jar_count(jar) == WAY_COOKIES_PER_DOMAIN && strncmp(all, "c1=1; ", 6) == 0, all);
    way_jar_free(jar);

    // The cookie in use is the last to go (§5.3 step 12, §5.4 step 3): the
    // oldest is sent once, alone at its own path, so when the 181st
    // arrives the second-oldest goes instead.
    jar = way_jar_new();
    hear(jar, "http://used.test/", false, "login=1; Path=/in", 0);
    for (int i = 1; i < WAY_COOKIES_PER_DOMAIN; i++) {
        snprintf(line, sizeof(line), "c%d=1; Path=/out", i);
        hear(jar, "http://used.test/", false, line, i);
    }
    jar_expect("limits: the oldest cookie, sent", jar, "http://used.test/in", false, 500,
               "login=1");
    hear(jar, "http://used.test/", false, "late=1; Path=/out", 600);
    const char *rest = sent(jar, "http://used.test/out", false, 700);
    expect("limits: past 180 the cookie used longest ago goes, not the one in use",
           way_jar_count(jar) == WAY_COOKIES_PER_DOMAIN && strncmp(rest, "c2=1; ", 6) == 0 &&
               strcmp(sent(jar, "http://used.test/in", false, 700), "login=1") == 0,
           rest);
    way_jar_free(jar);

    // The expired go before any limit is counted: 179 live and then one
    // that expires — the newest, so no other rule would pick it — then a
    // new one, and every live cookie stays.
    jar = way_jar_new();
    for (int i = 1; i < WAY_COOKIES_PER_DOMAIN; i++) {
        snprintf(line, sizeof(line), "c%d=1", i);
        hear(jar, "http://aged.test/", false, line, i);
    }
    hear(jar, "http://aged.test/", false, "gone=1; Max-Age=5", 300);
    hear(jar, "http://aged.test/", false, "late=1", 600);
    const char *kept = sent(jar, "http://aged.test/", false, 700);
    expect("limits: an expired cookie goes before a live one",
           way_jar_count(jar) == WAY_COOKIES_PER_DOMAIN && strncmp(kept, "c1=1; ", 6) == 0 &&
               strstr(kept, "gone=") == NULL,
           kept);
    way_jar_free(jar);

    jar = way_jar_new();
    for (int i = 0; i < WAY_COOKIES_MAX + 1; i++) {
        snprintf(line, sizeof(line), "http://d%d.test/", i / 100);
        char name[16];
        snprintf(name, sizeof(name), "n%d=1", i);
        hear(jar, line, false, name, i);
    }
    expect("limits: past 3000 in all the oldest goes",
           way_jar_count(jar) == WAY_COOKIES_MAX &&
               strstr(sent(jar, "http://d0.test/", false, 5000), "n0=1") == NULL &&
               strstr(sent(jar, "http://d0.test/", false, 5000), "n1=1") != NULL,
           NULL);
    way_jar_free(jar);

    // Every allocation failed in turn: nothing leaks and nothing crashes,
    // and the jar says only what it kept.
    for (size_t k = 1; k < 8; k++) {
        size_t before = live;
        allocations = 0;
        fail_at = k;
        way_jar_t *j = way_jar_new();
        if (j != NULL) {
            hear(j, "http://f.test/", false, "a=1", 1);
            hear(j, "http://f.test/", false, "b=2", 2);
            (void)sent(j, "http://f.test/", false, 3);
        }
        fail_at = 0;
        way_jar_free(j);
        expect("sweep: a failed allocation leaks nothing", live == before, NULL);
    }
}

// THE BUDGET a hop's Cookie line gets (WAY_COOKIE_LINE_MAX), through
// way_hop_headers at the least room a page's own hop has (libfetch's
// per-hop room less who is asking and a POST's Origin), and which cookies go
// when they do not all fit.
static void cookie_budget(void)
{
    const size_t hop_room = OS64_FETCH_HOP_FIELDS_MAX - WAY_IDENTITY_MAX - WAY_ORIGIN_LINE_MAX;
    static char lines[OS64_FETCH_HOP_FIELDS_MAX];
    char line[400];
    os64_url_t u = url_of("https://login.test/home");

    // A SITE'S 3 KB AND A LOGIN AFTER THEM: twelve cookies of about 250
    // bytes from the visits before, then the session the sign-in made,
    // newest of all. Every one goes, the session among them.
    way_jar_t *jar = way_jar_new();
    char value[241];
    memset(value, 'v', sizeof(value) - 1);
    value[sizeof(value) - 1] = '\0';
    for (int i = 0; i < 12; i++) {
        snprintf(line, sizeof(line), "pre%02d=%s; Path=/; Max-Age=100000", i, value);
        hear(jar, "https://login.test/", true, line, 10 + i);
    }
    hear(jar, "https://login.test/session", true,
         "user_session=SESSION; Path=/; Secure; HttpOnly; Max-Age=100000", 500);
    int32_t off = way_hop_headers(jar, "https://login.test/away", &u, true, 600, lines, hop_room);
    expect("budget: 3 KB of a site's cookies go whole, the login with them",
           off == 0 && strstr(lines, "user_session=SESSION") != NULL && strstr(lines, "pre00=") != NULL &&
               strstr(lines, "pre11=") != NULL && strstr(lines, "\r\nReferer: https://login.test/away\r\n") != NULL,
           NULL);
    way_jar_free(jar);

    // PAST THE BUDGET: forty of them (10 KB) and the login. The line stays
    // within WAY_COOKIE_LINE_MAX, the login goes, the oldest are the ones
    // left out, and the Referer still has its room after the cookies.
    jar = way_jar_new();
    for (int i = 0; i < 40; i++) {
        snprintf(line, sizeof(line), "pre%02d=%s; Path=/; Max-Age=100000", i, value);
        hear(jar, "https://login.test/", true, line, 10 + i);
    }
    hear(jar, "https://login.test/session", true,
         "user_session=SESSION; Path=/; Secure; HttpOnly; Max-Age=100000", 500);
    off = way_hop_headers(jar, "https://login.test/away", &u, true, 600, lines, hop_room);
    const char *end = strstr(lines, "\r\n");
    size_t cookie_line = end != NULL ? (size_t)(end - lines) + 2 : 0;
    expect("budget: past it, the newest go and the oldest are counted out",
           off > 0 && off < 40 && strstr(lines, "user_session=SESSION") != NULL &&
               strstr(lines, "pre39=") != NULL && strstr(lines, "pre00=") == NULL &&
               cookie_line + 1 <= WAY_COOKIE_LINE_MAX && cookie_line + 1 > WAY_COOKIE_LINE_MAX - 260 &&
               strstr(lines, "\r\nReferer: https://login.test/away\r\n") != NULL,
           lines + (cookie_line > 40 ? cookie_line - 40 : 0));
    // ...and the order on the line is still the RFC's: the login, newest
    // of all and at the same path as the rest, is written last.
    const char *session = strstr(lines, "user_session=");
    expect("budget: the chosen go in the RFC's order",
           session != NULL && strstr(session, "pre") == NULL && strncmp(lines, "Cookie: pre", 11) == 0, NULL);

    // A LOGIN, THEN A SCRIPT'S PILE: the session set HttpOnly at sign-in,
    // larger than any of what follows (so it is not merely the small one
    // that fits after the rest), and after it forty cookies a page set,
    // none HttpOnly. The session is kept first however much newer they
    // are; of them, the newest that fit.
    way_jar_free(jar);
    jar = way_jar_new();
    char login_cookie[400];
    snprintf(login_cookie, sizeof(login_cookie), "user_session=SESSION%0300d; Path=/; Secure; HttpOnly; Max-Age=100000",
             0);
    hear(jar, "https://login.test/session", true, login_cookie, 5);
    for (int i = 0; i < 40; i++) {
        snprintf(line, sizeof(line), "pile%02d=%s; Path=/; Max-Age=100000", i, value);
        hear(jar, "https://login.test/", true, line, 10 + i);
    }
    off = way_hop_headers(jar, NULL, &u, true, 600, lines, hop_room);
    expect("budget: an HttpOnly session outlasts a newer pile of a script's cookies",
           off > 0 && strstr(lines, "user_session=SESSION") != NULL && strstr(lines, "pile39=") != NULL &&
               strstr(lines, "pile00=") == NULL,
           NULL);

    // A smaller older cookie still fits where a large newer one did not.
    way_jar_free(jar);
    jar = way_jar_new();
    hear(jar, "http://fit.test/", false, "a=1", 1);
    hear(jar, "http://fit.test/", false, "big=0123456789", 2);
    hear(jar, "http://fit.test/", false, "c=3", 3);
    char out[12];
    int32_t left = -1;
    os64_url_t f = url_of("http://fit.test/");
    way_jar_cookies(jar, &f, false, 4, out, sizeof(out), &left);
    expect("budget: a cookie that does not fit is passed over, not the end of the choosing",
           strcmp(out, "a=1; c=3") == 0 && left == 1, out);
    way_jar_free(jar);

    // What a load notes of its hops: the most one left out, and its host.
    way_cookies_short_t s;
    memset(&s, 0, sizeof(s));
    os64_url_t a = url_of("https://a.test/"), b = url_of("https://b.test/");
    way_cookies_short_note(&s, &a, 0);
    expect("short: a hop that left nothing out is not noted", s.left == 0 && s.host[0] == '\0', NULL);
    way_cookies_short_note(&s, &a, 3);
    way_cookies_short_note(&s, &b, 2);
    expect("short: the most, and the host it went to", s.left == 3 && strcmp(s.host, "a.test") == 0, s.host);
    way_cookies_short_note(&s, &b, 5);
    expect("short: a worse one replaces it", s.left == 5 && strcmp(s.host, "b.test") == 0, s.host);
}

static void referrers(void)
{
    char out[512];
    os64_url_t to = url_of("https://a.test/x");
    expect("referer: same origin, the whole address, no fragment",
           way_referrer("https://a.test/p?q=1#frag", &to, out, sizeof(out)) &&
               strcmp(out, "https://a.test/p?q=1") == 0,
           out);
    to = url_of("https://b.test/");
    expect("referer: another origin, just the origin",
           way_referrer("https://a.test/p?q=1", &to, out, sizeof(out)) &&
               strcmp(out, "https://a.test/") == 0,
           out);
    to = url_of("http://a.test/");
    expect("referer: https to http, nothing", !way_referrer("https://a.test/p", &to, out, sizeof(out)),
           NULL);
    to = url_of("https://a.test/");
    expect("referer: http to https, the origin",
           way_referrer("http://a.test/p", &to, out, sizeof(out)) && strcmp(out, "http://a.test/") == 0,
           out);
    to = url_of("http://a.test:8080/z");
    expect("referer: a port is part of the origin",
           way_referrer("http://a.test:8080/p", &to, out, sizeof(out)) &&
               strcmp(out, "http://a.test:8080/p") == 0,
           out);
    to = url_of("http://a.test/z");
    expect("referer: another port is another origin",
           way_referrer("http://a.test:8080/p", &to, out, sizeof(out)) &&
               strcmp(out, "http://a.test:8080/") == 0,
           out);
    to = url_of("https://a.test:443/z");
    expect("referer: the default port spelled is the same origin",
           way_referrer("https://a.test/p", &to, out, sizeof(out)) &&
               strcmp(out, "https://a.test/p") == 0,
           out);
    expect("referer: a page from disk names nothing",
           !way_referrer("file:///home/page.html", &to, out, sizeof(out)), NULL);
    expect("referer: no page names nothing", !way_referrer(NULL, &to, out, sizeof(out)), NULL);
}

// A page's script (document.cookie): it reads what a request would carry
// less the HttpOnly cookies, may not set an HttpOnly one, and may not
// replace one (RFC 6265 § 5.3 step 11.2, § 5.4 step 1).
static const char *script_read(way_jar_t *jar, const char *page, bool encrypted, int64_t now)
{
    static char out[4096];
    os64_url_t u = url_of(page);
    way_jar_script_cookies(jar, &u, encrypted, now, out, sizeof(out), NULL);
    return out;
}

static void script_hear(way_jar_t *jar, const char *page, bool encrypted, const char *line, int64_t now)
{
    os64_url_t u = url_of(page);
    way_jar_script_hear(jar, &u, encrypted, line, strlen(line), now);
}

static void cookie_scripts(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "http://s.test/", false, "session=secret; HttpOnly", 100);
    hear(jar, "http://s.test/", false, "theme=dark", 100);
    expect("script: an HttpOnly cookie is not read", strcmp(script_read(jar, "http://s.test/", false, 101), "theme=dark") == 0,
           script_read(jar, "http://s.test/", false, 101));
    jar_expect("script: a request still carries it", jar, "http://s.test/", false, 101, "session=secret; theme=dark");
    script_hear(jar, "http://s.test/", false, "late=1; HttpOnly", 102);
    script_hear(jar, "http://s.test/", false, "session=forged", 102);
    script_hear(jar, "http://s.test/", false, "lang=en", 102);
    jar_expect("script: may not set an HttpOnly cookie nor replace one", jar, "http://s.test/", false, 103,
               "session=secret; theme=dark; lang=en");
    script_hear(jar, "http://s.test/", false, "session=forged; Domain=s.test", 103);
    hear(jar, "http://s.test/", false, "sid=secret; Domain=s.test; HttpOnly", 103);
    script_hear(jar, "http://s.test/", false, "sid=forged", 103);
    jar_expect("script: nor set one beside it that differs only in being host-only", jar,
               "http://s.test/", false, 103, "session=secret; theme=dark; lang=en; sid=secret");
    {
        os64_url_t u = url_of("http://s.test/");
        int32_t left = 0;
        expect("script: a read with no room says what did not fit",
               way_jar_script_cookies(jar, &u, false, 103, NULL, 0, &left) == 0 && left == 2, NULL);
    }
    script_hear(jar, "http://s.test/", false, "theme=light", 104);
    expect("script: replaces a cookie it may see", strcmp(script_read(jar, "http://s.test/", false, 105), "theme=light; lang=en") == 0,
           script_read(jar, "http://s.test/", false, 105));
    way_jar_free(jar);
}

// ── Kept across restarts (cookies.txt) ──────────────────────────────────

// The jar's file text, in a buffer that stays valid until the next call.
static const char *file_of(way_jar_t *jar, int64_t now)
{
    static char text[1 << 16];
    size_t len = 0;
    char *t = way_jar_text(jar, now, &len);
    snprintf(text, sizeof(text), "%s", t != NULL ? t : "(no memory)");
    expect("file: the length is the text's", t == NULL || len == strlen(t), NULL);
    os64_free(t);
    return text;
}

static way_jar_read_t read_into(way_jar_t *jar, const char *text, int64_t now)
{
    way_jar_read_t r;
    way_jar_read(jar, text, strlen(text), now, &r);
    return r;
}

static void cookie_file_round_trip(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "https://h.test/a/page", true, "host=1; Max-Age=1000", 100);
    hear(jar, "https://www.d.test/", true, "dom=2; Domain=d.test; Path=/; Max-Age=1000", 101);
    hear(jar, "https://h.test/", true, "sid=3; Path=/; Secure; HttpOnly; Max-Age=1000", 102);
    hear(jar, "https://h.test/", true, "__Host-tok=4; Path=/; Secure; Max-Age=1000", 103);
    hear(jar, "https://h.test/", true, "__Secure-s=5; Path=/x; Secure; Max-Age=1000", 104);
    hear(jar, "https://h.test/", true, "session=6; Path=/", 105);
    hear(jar, "https://h.test/", true, "brief=7; Path=/; Max-Age=50", 106);
    hear(jar, "https://h.test/", true, "empty=; Path=/; Max-Age=1000", 107);
    const char *text = file_of(jar, 200);
    expect("file: Netscape's first line, then what the file is", strncmp(text, "# Netscape HTTP Cookie File\n", 28) == 0 &&
           strstr(text, "sign in as you") != NULL, text);
    expect("file: a host-only cookie, its directory's path",
           strstr(text, "\nh.test\tFALSE\t/a\tFALSE\t1100\thost\t1\n") != NULL, text);
    expect("file: a domain cookie, spelled with its dot",
           strstr(text, "\n.d.test\tTRUE\t/\tFALSE\t1101\tdom\t2\n") != NULL, text);
    expect("file: HttpOnly as curl writes it",
           strstr(text, "\n#HttpOnly_h.test\tFALSE\t/\tTRUE\t1102\tsid\t3\n") != NULL, text);
    expect("file: the prefixed cookies", strstr(text, "\th.test\tFALSE\t/\tTRUE\t1103\t__Host-tok\t4\n") == NULL &&
           strstr(text, "\nh.test\tFALSE\t/\tTRUE\t1103\t__Host-tok\t4\n") != NULL &&
           strstr(text, "\nh.test\tFALSE\t/x\tTRUE\t1104\t__Secure-s\t5\n") != NULL, text);
    expect("file: an empty value is an empty field",
           strstr(text, "\nh.test\tFALSE\t/\tFALSE\t1107\tempty\t\n") != NULL, text);
    expect("file: a session cookie is never written, an expired one neither",
           strstr(text, "session") == NULL && strstr(text, "brief") == NULL, text);
    expect("file: oldest first", strstr(text, "\thost\t") < strstr(text, "\tdom\t") &&
           strstr(text, "\tdom\t") < strstr(text, "\tsid\t") && strstr(text, "\tsid\t") < strstr(text, "\tempty\t"), text);

    way_jar_t *back = way_jar_new();
    way_jar_read_t r = read_into(back, text, 300);
    expect("file: read back whole", r.read == 6 && r.refused == 0 && !r.short_of_memory && way_jar_count(back) == 6, NULL);
    jar_expect("file: what the host is sent is what it was", back, "https://h.test/a/b", true, 300,
               sent(jar, "https://h.test/a/b", true, 300));
    jar_expect("file: the domain cookie reaches a name under it", back, "https://x.d.test/", true, 300, "dom=2");
    jar_expect("file: a secure cookie stays secure", back, "http://h.test/x/y", false, 300, "empty=");
    expect("file: an HttpOnly cookie stays out of a script's reach",
           strstr(script_read(back, "https://h.test/", true, 300), "sid=") == NULL, NULL);
    expect("file: what was read is no change a file has still to hear", way_jar_changes(back) == 0, NULL);
    expect("file: and writes back the same", strcmp(file_of(back, 300), file_of(jar, 300)) == 0 ||
           strcmp(strchr(file_of(back, 300), '\n'), strchr(file_of(jar, 300), '\n')) == 0, NULL);
    expect("file: an expired line is not read", read_into(back, text, 1150).read == 0, NULL);
    way_jar_free(back);
    way_jar_free(jar);

    // Oldest first by AGE, not by where the jar keeps them: a cookie set
    // again keeps its age (§5.3 step 11) and moves in the jar.
    jar = way_jar_new();
    hear(jar, "http://age.test/", false, "a=1; Max-Age=1000", 10);
    hear(jar, "http://age.test/", false, "b=2; Max-Age=1000", 11);
    hear(jar, "http://age.test/", false, "c=3; Max-Age=1000", 12);
    hear(jar, "http://age.test/", false, "a=9; Max-Age=1000", 13);
    text = file_of(jar, 20);
    expect("file: oldest first, a cookie set again keeping its place", strstr(text, "\ta\t9\n") != NULL &&
           strstr(text, "\ta\t9\n") < strstr(text, "\tb\t2\n") && strstr(text, "\tb\t2\n") < strstr(text, "\tc\t3\n"),
           text);
    way_jar_free(jar);

    // A Max-Age past any calendar is written as the most a line holds, and
    // read back.
    jar = way_jar_new();
    hear(jar, "https://h.test/", true, "forever=1; Path=/; Max-Age=99999999999999999999999", 100);
    text = file_of(jar, 200);
    back = way_jar_new();
    expect("file: a cookie past any calendar is written as a line can hold it, and read back",
           strstr(text, "\t999999999999999999\tforever\t1\n") != NULL && read_into(back, text, 300).read == 1, text);
    way_jar_free(back);
    way_jar_free(jar);
}

static void cookie_file_hostile(void)
{
    static char text[WAY_JAR_LINE_MAX * 2 + 4096];
    size_t n = (size_t)snprintf(text, sizeof(text),
        "# a comment\n"
        "\n"
        "ok.test\tFALSE\t/\tFALSE\t5000\tgood\t1\r\n"           // CR LF is a line end
        "ok.test\tFALSE\t/\tFALSE\t5000\tsix\n"                  // six fields
        "ok.test\tFALSE\t/\tFALSE\t5000\ta\tb\tc\n"              // eight
        "ok.test\tMAYBE\t/\tFALSE\t5000\tflag\t1\n"
        "ok.test\tFALSE\t/\tYES\t5000\tflag2\t1\n"
        "ok.test\tFALSE\t/\tFALSE\tsoon\tnum\t1\n"
        "ok.test\tFALSE\t/\tFALSE\t-5\tneg\t1\n"
        "ok.test\tFALSE\t/\tFALSE\t1234567890123456789\thuge\t1\n"
        "ok.test\tFALSE\trel\tFALSE\t5000\tpath\t1\n"
        ".com\tTRUE\t/\tFALSE\t5000\tsuffix\t1\n"                // a single label's every name
        ".co.uk\tTRUE\t/\tFALSE\t5000\tsuffix2\t1\n"             // ...or a listed suffix's
        "\tFALSE\t/\tFALSE\t5000\tnohost\t1\n"
        "ok..test\tFALSE\t/\tFALSE\t5000\tdots\t1\n"
        ".ok.test\tTRUE\t/\tTRUE\t5000\t__Host-x\t1\n"            // a __Host- cookie with a Domain
        "ok.test\tFALSE\t/sub\tTRUE\t5000\t__Host-y\t1\n"         // ...or a path other than /
        "ok.test\tFALSE\t/\tFALSE\t5000\t__Secure-z\t1\n"        // a __Secure- one not Secure
        "ok.test\tFALSE\t/\tFALSE\t5000\tctl\ta\x01z\n"
        "ok.test\tFALSE\t/\tFALSE\t5000\ta=b\tc\n"                // a name no Set-Cookie makes
        "ok.test\tFALSE\t/\tFALSE\t5000\tsemi\tx;y\n"              // ...nor a value
        "ok.test\tFALSE\t/\tFALSE\t5000\t\t\n"                   // no name, no value
        "ok.test\tFALSE\t/\tFALSE\t0\tsession\t1\n"              // curl's session line: not refused, not read
        "ok.test\tFALSE\t/\tFALSE\t10\told\t1\n"                 // expired: the same
        "#HttpOnly_ok.test\tFALSE\t/\tTRUE\t5000\thidden\t1\n"
        ".sub.ok.test\tTRUE\t/\tFALSE\t5000\twide\t1\n");
    // A line past WAY_JAR_LINE_MAX, and a value past WAY_COOKIE_BYTES_MAX.
    n += (size_t)snprintf(text + n, sizeof(text) - n, "ok.test\tFALSE\t/\tFALSE\t5000\tlong\t");
    memset(text + n, 'v', WAY_JAR_LINE_MAX);
    n += WAY_JAR_LINE_MAX;
    n += (size_t)snprintf(text + n, sizeof(text) - n, "\nok.test\tFALSE\t/\tFALSE\t5000\tbig\t");
    memset(text + n, 'v', WAY_COOKIE_BYTES_MAX);
    n += WAY_COOKIE_BYTES_MAX;
    n += (size_t)snprintf(text + n, sizeof(text) - n, "\nok.test\tFALSE\t/\tFALSE\t5000\tlast\t1");   // no newline at the end
    way_jar_t *jar = way_jar_new();
    way_jar_read_t r;
    way_jar_read(jar, text, n, 100, &r);
    expect("hostile: every malformed or refused line is skipped and counted, the rest read",
           r.read == 4 && r.refused == 21 && !r.short_of_memory, NULL);
    jar_expect("hostile: what was read", jar, "https://ok.test/", true, 100, "good=1; hidden=1; last=1");
    jar_expect("hostile: a domain cookie with two labels", jar, "https://a.sub.ok.test/", true, 100, "wide=1");
    // A NUL inside a line is no line at all; the reader is handed bytes.
    static const char nul[] = "ok.test\tFALSE\t/\tFALSE\t5000\tz\t1\0tail\nok.test\tFALSE\t/\tFALSE\t5000\tafter\t1\n";
    way_jar_read(jar, nul, sizeof(nul) - 1, 100, &r);
    expect("hostile: a NUL in a line refuses it and reading goes on", r.read == 1 && r.refused == 1, NULL);
    // Every lone fragment of a line, and nothing at all, is safe.
    const char *good = "ok.test\tFALSE\t/\tTRUE\t5000\tsecure\tv\n";
    for (size_t k = 0; k <= strlen(good); k++) {
        char *piece = malloc(k > 0 ? k : 1);
        memcpy(piece, good, k);
        way_jar_read(jar, piece, k, 100, &r);
        free(piece);
    }
    way_jar_read(jar, NULL, 0, 100, &r);
    expect("hostile: fragments and nothing are read safely", r.read == 0 && r.refused == 0, NULL);
    way_jar_free(jar);

    // The caps: 200 lines for one domain keep 180; past 3000 in all, 3000.
    static char many[(WAY_COOKIES_MAX + 10) * 48];
    size_t m = 0;
    for (int i = 0; i < 200; i++)
        m += (size_t)snprintf(many + m, sizeof(many) - m, "one.test\tFALSE\t/\tFALSE\t5000\tc%d\t1\n", i);
    jar = way_jar_new();
    way_jar_read(jar, many, m, 100, &r);
    expect("caps: a domain keeps WAY_COOKIES_PER_DOMAIN", r.read == 200 && way_jar_count(jar) == WAY_COOKIES_PER_DOMAIN,
           NULL);
    way_jar_free(jar);
    // A domain full of cookies in use, and a file naming one more: the one
    // read is the least used and is the one let go (under ASan: its
    // domain's string is not read after it goes).
    jar = way_jar_new();
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN; i++) {
        char line[32];
        snprintf(line, sizeof(line), "u%d=1; Max-Age=5000", i);
        hear(jar, "http://one.test/", false, line, 100);
    }
    (void)sent(jar, "http://one.test/", false, 100);
    static const char kLate[] = "one.test\tFALSE\t/\tFALSE\t5000\tlate\t1\n";
    way_jar_read(jar, kLate, sizeof(kLate) - 1, 100, &r);
    expect("caps: a cookie read into a full domain of cookies in use is the one let go",
           r.read == 1 && way_jar_count(jar) == WAY_COOKIES_PER_DOMAIN &&
               strstr(sent(jar, "http://one.test/", false, 100), "late=") == NULL,
           NULL);
    way_jar_free(jar);
    m = 0;
    for (int i = 0; i < WAY_COOKIES_MAX + 10; i++)
        m += (size_t)snprintf(many + m, sizeof(many) - m, "d%d.test\tFALSE\t/\tFALSE\t5000\tc\t1\n", i);
    jar = way_jar_new();
    way_jar_read(jar, many, m, 100, &r);
    expect("caps: the jar keeps WAY_COOKIES_MAX", way_jar_count(jar) == WAY_COOKIES_MAX, NULL);
    way_jar_free(jar);
}

// One window's save, as a face does it: the file read into a jar of its
// own, this jar's changes over it, the text written, the changes marked
// heard, and the file followed so this window learns what the other set
// and let go.
static void save_window(way_jar_t *jar, char *file, size_t cap, int64_t now)
{
    uint64_t through = way_jar_changes(jar);
    way_jar_t *merged = way_jar_new();
    way_jar_read(merged, file, strlen(file), now, NULL);
    way_jar_overlay(merged, jar, through, now);
    size_t len;
    char *text = way_jar_text(merged, now, &len);
    snprintf(file, cap, "%s", text);
    os64_free(text);
    way_jar_free(merged);
    way_jar_saved(jar, through);
    way_jar_follow(jar, file, strlen(file), now, NULL);
}

static void cookie_file_two_windows(void)
{
    static char file[1 << 14];
    snprintf(file, sizeof(file), "w.test\tFALSE\t/\tFALSE\t9000\tx\t0\nw.test\tFALSE\t/\tFALSE\t9000\tz\t0\n");
    way_jar_t *a = way_jar_new(), *b = way_jar_new();
    way_jar_read(a, file, strlen(file), 100, NULL);
    way_jar_read(b, file, strlen(file), 100, NULL);
    hear(a, "http://w.test/", false, "x=A; Max-Age=5000", 110);
    expect("windows: a kept cookie set is a change", way_jar_changes(a) != 0, NULL);
    hear(b, "http://w.test/", false, "y=B; Max-Age=5000", 111);
    hear(b, "http://w.test/", false, "z=gone; Max-Age=0", 112);
    hear(b, "http://w.test/", false, "s=session", 113);
    save_window(a, file, sizeof(file), 120);
    save_window(b, file, sizeof(file), 121);
    expect("windows: each one's change kept, the other's not undone, the one let go gone",
           strstr(file, "\tx\tA\n") != NULL && strstr(file, "\ty\tB\n") != NULL && strstr(file, "\tz\t") == NULL &&
               strstr(file, "\ts\t") == NULL, file);
    jar_expect("windows: the second learned the first's at its save", b, "http://w.test/", false, 122, "x=A; y=B; s=session");
    way_jar_t *probe = way_jar_new();
    way_jar_overlay(probe, b, way_jar_changes(b), 122);
    expect("windows: a save leaves nothing to hear", way_jar_count(probe) == 0, NULL);
    way_jar_free(probe);
    // The first saves again for a change of its own: what the second wrote
    // stands, and the first, reading the file back, learns it.
    hear(a, "http://w.test/", false, "w=1; Max-Age=5000", 130);
    save_window(a, file, sizeof(file), 131);
    expect("windows: a later save of the first keeps the second's", strstr(file, "\ty\tB\n") != NULL &&
           strstr(file, "\tw\t1\n") != NULL && strstr(file, "\tx\tA\n") != NULL, file);
    // (y is new to the first when it follows the file at 131, so it is the
    // youngest there; z, which the second let go, the first lets go too.)
    jar_expect("windows: and the first sends what the second set, not what it let go", a, "http://w.test/", false,
               132, "x=A; w=1; y=B");
    // The same cookie changed in both: the later save is the newer change.
    hear(a, "http://w.test/", false, "x=A2; Max-Age=5000", 140);
    hear(b, "http://w.test/", false, "x=B2; Max-Age=5000", 141);
    save_window(a, file, sizeof(file), 142);
    save_window(b, file, sizeof(file), 143);
    expect("windows: one cookie, the later change", strstr(file, "\tx\tB2\n") != NULL && strstr(file, "\tx\tA2\n") == NULL,
           file);
    // A change not yet saved outranks the file: reading it in leaves the
    // window's own.
    hear(a, "http://w.test/", false, "x=mine; Max-Age=5000", 150);
    way_jar_read(a, file, strlen(file), 151, NULL);
    jar_expect("windows: a change of this window's stands against the file", a, "http://w.test/", false, 151,
               "x=mine; w=1; y=B");
    way_jar_follow(a, file, strlen(file), 151, NULL);
    jar_expect("windows: following the file too", a, "http://w.test/", false, 151, "x=mine; w=1; y=B");
    // A session cookie in a kept one's place takes it out of the file.
    hear(a, "http://w.test/", false, "w=now-a-session", 160);
    save_window(a, file, sizeof(file), 161);
    expect("windows: a kept cookie made a session cookie leaves the file", strstr(file, "\tw\t") == NULL &&
           strstr(file, "\tx\tmine\n") != NULL, file);
    // A page's script setting a kept cookie is a change like any.
    uint64_t before = way_jar_changes(a);
    script_hear(a, "http://w.test/", false, "js=1; Max-Age=5000", 170);
    expect("windows: a script's kept cookie is a change", way_jar_changes(a) > before, NULL);
    hear(a, "http://w.test/", false, "plain=session", 171);
    expect("windows: a session cookie beside nothing kept is not", way_jar_changes(a) == before + 1, NULL);
    // Clear cookies in the second empties the file; the first, following
    // it, lets go every kept cookie but the one it has not saved yet, and
    // keeps its session cookies.
    way_jar_clear(b);
    size_t len;
    char *empty = way_jar_text(b, 180, &len);
    snprintf(file, sizeof(file), "%s", empty);
    os64_free(empty);
    way_jar_follow(a, file, strlen(file), 181, NULL);
    jar_expect("windows: a file cleared elsewhere is followed", a, "http://w.test/", false, 182,
               "w=now-a-session; js=1; plain=session");
    way_jar_free(a);
    way_jar_free(b);
}

// A LINK'S CHANGE AND THE FILE (WINDOW_OPEN.md § 8, WO.4's rulings § 2.1).
// A change heard over a link is laid into the receiving jar either
// NUMBERED for the file, as a hear numbers it (stood for here by hearing
// the same Set-Cookie), or UNNUMBERED, as a file's line goes in (stood for
// by reading a one-line text). These are the interleavings that decide
// which: each window saving as cookies.c's write_now does (save_window),
// and following the file as its look before a navigation does.
// ── Linked windows ──────────────────────────────────────────────────────

static uint8_t s_wire[1 << 16];

static void count_ring(void *ctx)
{
    (*(int *)ctx)++;
}

// What `from` has for the link past `*cursor`, leaving out what came from
// that link (`skip`), applied in `to` as told by its link `slot`; the
// cursor moved to what the bytes cover.
static way_jar_applied_t link_pass(way_jar_t *from, uint8_t skip, uint64_t *cursor, way_jar_t *to, uint8_t slot,
                                   int64_t now)
{
    way_jar_applied_t counts;
    memset(&counts, 0, sizeof(counts));
    uint64_t through;
    size_t n = way_jar_tell(from, *cursor, skip, s_wire, sizeof(s_wire), &through);
    expect("link: told bytes apply", way_jar_apply(to, s_wire, n, slot, now, &counts), NULL);
    *cursor = through;
    return counts;
}

static way_jar_t *watched(int *rings)
{
    way_jar_t *jar = way_jar_new();
    expect("link: a new jar is watched", way_jar_watch(jar, false, 100, rings != NULL ? count_ring : NULL, rings),
           NULL);
    return jar;
}

static void cookie_link_round_trip(void)
{
    int rings_a = 0, rings_b = 0;
    way_jar_t *a = watched(&rings_a), *b = watched(&rings_b);
    hear(a, "https://www.example.test/app/x", true,
         "id=s1; Domain=example.test; Path=/app; Secure; HttpOnly; SameSite=Strict; Max-Age=3000", 100);
    hear(a, "http://a.test/", false, "s=session", 100);
    expect("link: two changes, one ring", rings_a == 1, NULL);
    uint64_t cur = 0;
    way_jar_applied_t c = link_pass(a, 1, &cur, b, 1, 101);
    expect("link: two sets applied", c.set == 2 && c.same == 0 && c.removed == 0, NULL);
    expect("link: the cursor is through the latest stamp", cur == way_jar_tells(a), NULL);
    expect("link: the receiver rings for its other links", rings_b == 1, NULL);

    // Every field: told from stamp 0, the receiver writes what the sender
    // wrote, byte for byte (the age it was told included).
    static uint8_t mine[4096];
    uint64_t t1, t2;
    size_t n1 = way_jar_tell(a, 0, 0, mine, sizeof(mine), &t1);
    size_t n2 = way_jar_tell(b, 0, 0, s_wire, sizeof(s_wire), &t2);
    expect("link: every field told and applied", n1 > 0 && n1 == n2 && memcmp(mine, s_wire, n1) == 0, NULL);
    jar_expect("link: the receiver sends what it was told", b, "https://shop.example.test/app/", true, 102,
               "id=s1");
    expect("link: the receiver's file keeps the kept one, numbered",
           strstr(file_of(b, 102), "#HttpOnly_.example.test\tTRUE\t/app\tTRUE\t3100\tid\ts1\n") != NULL &&
               way_jar_changes(b) > 0,
           file_of(b, 102));
    expect("link: and not the session one", strstr(file_of(b, 102), "\ts\t") == NULL, NULL);

    // The same value set again, many times between two tells: one ring,
    // one change told, and the receiver stamps nothing and rings nothing.
    for (int i = 0; i < 10; i++)
        hear(a, "http://a.test/", false, "s=session", 101);
    expect("link: a page setting one value every frame rings once a tell", rings_a == 2, NULL);
    uint64_t stamps_b = way_jar_tells(b);
    int rang_b = rings_b;
    c = link_pass(a, 1, &cur, b, 1, 101);
    expect("link: a value set again is one change told, and changes nothing there",
           c.same == 1 && c.set == 0 && way_jar_tells(b) == stamps_b && rings_b == rang_b, NULL);

    // A same-length replacement within one second.
    hear(a, "http://a.test/", false, "p=AAAA; Max-Age=3600", 102);
    link_pass(a, 1, &cur, b, 1, 102);
    hear(a, "http://a.test/", false, "p=BBBB; Max-Age=3600", 102);
    c = link_pass(a, 1, &cur, b, 1, 102);
    expect("link: a same-length replacement in one second is applied", c.set == 1 && c.same == 0, NULL);
    jar_expect("link: the receiver sends the new value", b, "http://a.test/", false, 102, "s=session; p=BBBB");

    // The same value with any other field changed is a change.
    static const char *const kFields[] = {"p=BBBB; Max-Age=7200", "p=BBBB; Max-Age=7200; HttpOnly",
                                          "p=BBBB; Max-Age=7200; HttpOnly; SameSite=Lax"};
    for (size_t i = 0; i < sizeof(kFields) / sizeof(kFields[0]); i++) {
        hear(a, "http://a.test/", false, kFields[i], 102);
        c = link_pass(a, 1, &cur, b, 1, 102);
        char why[96];
        snprintf(why, sizeof(why), "link: the same value with another field is a change (%zu)", i);
        expect(why, c.set == 1 && c.same == 0, NULL);
    }
    expect("link: the receiver's file has the new expiry", strstr(file_of(b, 102), "\t7302\tp\tBBBB\n") != NULL,
           file_of(b, 102));

    // Let go and set again before a tell: one set, no removal.
    hear(a, "http://a.test/", false, "p=gone; Max-Age=0", 102);
    hear(a, "http://a.test/", false, "p=BBBB; Max-Age=7200; HttpOnly; SameSite=Lax", 102);
    c = link_pass(a, 1, &cur, b, 1, 102);
    expect("link: a cookie let go and set again is told as set, not let go", c.removed == 0 && c.same == 1, NULL);

    // A site's removal; then one of a cookie the receiver does not hold.
    uint64_t numbered = way_jar_changes(b);
    hear(a, "http://a.test/", false, "p=gone; Max-Age=0", 103);
    c = link_pass(a, 1, &cur, b, 1, 103);
    expect("link: a site's removal is applied, and the file told", c.removed == 1 && way_jar_changes(b) > numbered,
           NULL);
    jar_expect("link: the receiver lets it go", b, "http://a.test/", false, 103, "s=session");
    way_jar_t *other = watched(NULL), *none = way_jar_new();
    hear(other, "http://a.test/", false, "q=1", 103);
    hear(other, "http://a.test/", false, "q=gone; Max-Age=0", 103);
    uint64_t from_zero = 0;
    c = link_pass(other, 0, &from_zero, none, 1, 103);
    expect("link: a removal of a cookie the receiver does not hold changes nothing",
           c.removed == 0 && c.same == 1 && way_jar_count(none) == 0, NULL);
    way_jar_free(other);
    way_jar_free(none);

    // The expiry of a cookie every link has heard is not told: each jar
    // purges it by its own clock.
    hear(a, "http://a.test/", false, "e=1; Max-Age=5", 104);
    link_pass(a, 1, &cur, b, 1, 104);
    way_jar_told(a, cur);
    hear(a, "http://a.test/", false, "f=1", 110);              // purges e in a
    c = link_pass(a, 1, &cur, b, 1, 110);
    expect("link: an expiry every link heard is not told", c.removed == 0 && c.same == 0 && c.set == 1, NULL);
    jar_expect("link: the receiver's clock lets it go", b, "http://a.test/", false, 110, "s=session; f=1");

    // A cookie that expires before a link has heard it leaves a removal:
    // that link may hold the version before, which its clock keeps.
    hear(a, "http://a.test/", false, "g=1; Max-Age=1", 130);
    sent(a, "http://a.test/", false, 132);                     // purges g, told
    uint64_t through;
    size_t told = way_jar_tell(a, cur, 1, s_wire, sizeof(s_wire), &through);
    expect("link: a cookie expired before its tell is told as a removal",
           told > 0 && s_wire[0] == 1 && through == way_jar_tells(a) && through > cur, NULL);
    c = link_pass(a, 1, &cur, b, 1, 132);
    expect("link: which a receiver that never held it lets go by", c.same == 1 && c.removed == 0, NULL);

    // A set whose expiry passes on the way is dropped, as the receiver's
    // clock would.
    hear(a, "http://a.test/", false, "h=1; Max-Age=2", 140);
    c = link_pass(a, 1, &cur, b, 1, 145);
    expect("link: a set past its expiry on the way is dropped", c.dropped == 1 && c.set == 0, NULL);
    jar_expect("link: and not held", b, "http://a.test/", false, 145, "s=session; f=1");

    // Clear: each cookie let go is told.
    way_jar_clear(a);
    c = link_pass(a, 1, &cur, b, 1, 111);
    expect("link: Clear reaches the linked window", c.removed == 3 && way_jar_count(b) == 0, NULL);
    way_jar_free(a);
    way_jar_free(b);
}

// A cookie let go past a limit is told ahead of the set that let it go,
// so the receiver, whose own uses would pick another, lets go of the same.
static void cookie_link_limits(void)
{
    way_jar_t *a = watched(NULL), *b = watched(NULL);
    char url[64], line[64];
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN; i++) {
        snprintf(url, sizeof(url), "http://d.test/p%d/x", i);
        snprintf(line, sizeof(line), "c%d=v; Path=/p%d", i, i);
        hear(a, url, false, line, 100);
    }
    uint64_t cur = 0;
    link_pass(a, 1, &cur, b, 1, 100);
    jar_expect("link limits: the receiver uses c0, the sender does not", b, "http://d.test/p0/", false, 101,
               "c0=v");
    hear(a, "http://d.test/p180/x", false, "c180=v; Path=/p180", 102);
    way_jar_applied_t c = link_pass(a, 1, &cur, b, 1, 102);
    expect("link limits: the removal, then the set, and nothing of the receiver's own let go",
           c.removed == 1 && c.set == 1 && c.evicted == 0 && way_jar_count(b) == WAY_COOKIES_PER_DOMAIN, NULL);
    jar_expect("link limits: the receiver let go of the sender's choice", b, "http://d.test/p0/", false, 103, "");
    jar_expect("link limits: and kept its own stalest", b, "http://d.test/p1/", false, 103, "c1=v");

    // A receiver full of cookies of its own lets one go after a set, by
    // its own rule, and says so.
    way_jar_t *full = way_jar_new();
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN; i++) {
        snprintf(line, sizeof(line), "o%d=v", i);
        hear(full, "http://d.test/", false, line, 100);
    }
    way_jar_t *one = watched(NULL);
    hear(one, "http://d.test/", false, "fresh=1", 104);
    uint64_t from_zero = 0;
    c = link_pass(one, 0, &from_zero, full, 1, 104);
    expect("link limits: a full receiver lets one of its own go, counted",
           c.set == 1 && c.evicted == 1 && way_jar_count(full) == WAY_COOKIES_PER_DOMAIN, NULL);
    way_jar_free(one);
    way_jar_free(full);
    way_jar_free(a);
    way_jar_free(b);

    // Past WAY_COOKIES_MAX removals waiting, the one stamped longest ago is
    // forgotten untold, and counted.
    way_jar_t *many = watched(NULL), *peer = way_jar_new();
    for (int i = 0; i <= WAY_COOKIES_MAX; i++) {
        snprintf(url, sizeof(url), "http://d%d.test/", i);
        hear(many, url, false, "g=v", 100);
        hear(many, url, false, "g=v; Max-Age=0", 100);
    }
    expect("link limits: one removal past WAY_COOKIES_MAX forgotten, counted",
           way_jar_forgotten(many) == 1 && way_jar_forgotten(peer) == 0, NULL);
    hear(peer, "http://d0.test/", false, "g=v", 100);
    hear(peer, "http://d1.test/", false, "g=v", 100);
    uint64_t at = 0;
    link_pass(many, 0, &at, peer, 1, 100);
    jar_expect("link limits: the forgotten removal is not told", peer, "http://d0.test/", false, 101, "g=v");
    jar_expect("link limits: the next one is", peer, "http://d1.test/", false, 101, "");
    way_jar_free(many);
    way_jar_free(peer);
}

// Every change after `*cursor` told in tells of at most `cap` bytes, each
// applied as it arrives; answers how many tells it took.
static int link_in_pieces(way_jar_t *from, uint64_t *cursor, way_jar_t *to, size_t cap, int64_t now,
                          way_jar_applied_t *sum)
{
    memset(sum, 0, sizeof(*sum));
    int tells = 0;
    while (*cursor < way_jar_tells(from) && tells < 100) {
        uint64_t through;
        size_t n = way_jar_tell(from, *cursor, 1, s_wire, cap, &through);
        if (through == *cursor)
            break;
        way_jar_applied_t c;
        way_jar_apply(to, s_wire, n, 1, now, &c);
        sum->set += c.set;
        sum->removed += c.removed;
        sum->same += c.same;
        sum->dropped += c.dropped;
        sum->evicted += c.evicted;
        *cursor = through;
        tells++;
    }
    return tells;
}

// The cases PR #894's first review found.
static void cookie_link_review(void)
{
    char url[64], line[64];

    // A set and the removal a limit made for it, cut into two tells: the
    // removal is stamped first, so it arrives first however the tells are
    // cut, and both jars let go of the same cookie.
    way_jar_t *a = watched(NULL), *b = watched(NULL);
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN; i++) {
        snprintf(url, sizeof(url), "http://d.test/p%d/x", i);
        snprintf(line, sizeof(line), "c%d=v; Path=/p%d", i, i);
        hear(a, url, false, line, 100);
    }
    uint64_t cur = 0;
    link_pass(a, 1, &cur, b, 1, 100);
    sent(b, "http://d.test/p0/", false, 101);                 // b's stalest is c1, a's c0
    hear(a, "http://d.test/p180/x", false, "c180=v; Path=/p180", 102);
    way_jar_applied_t sum;
    int tells = link_in_pieces(a, &cur, b, 48, 102, &sum);
    expect("link review: the removal and the set went in two tells", tells == 2, NULL);
    expect("link review: the sender's choice let go, none of the receiver's own",
           sum.removed == 1 && sum.set == 1 && sum.evicted == 0 && way_jar_count(b) == WAY_COOKIES_PER_DOMAIN,
           NULL);
    jar_expect("link review: c0 gone in both", b, "http://d.test/p0/", false, 103, "");
    jar_expect("link review: the receiver keeps c1", b, "http://d.test/p1/", false, 103, "c1=v");
    jar_expect("link review: and holds c180", b, "http://d.test/p180/", false, 103, "c180=v");
    way_jar_free(a);
    way_jar_free(b);

    // A receiver at its limit with an expired cookie in it lets the
    // expired one go, not a live one, before an applied set is counted.
    way_jar_t *full = way_jar_new();
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN - 1; i++) {
        snprintf(line, sizeof(line), "o%d=v", i);
        hear(full, "http://d.test/", false, line, 100);
    }
    hear(full, "http://d.test/", false, "z=1; Max-Age=1", 100);
    way_jar_t *one = watched(NULL);
    hear(one, "http://d.test/", false, "fresh=1", 105);
    uint64_t from_zero = 0;
    way_jar_applied_t c = link_pass(one, 0, &from_zero, full, 1, 105);
    expect("link review: an expired cookie goes ahead of a live one",
           c.set == 1 && c.evicted == 0 && way_jar_count(full) == WAY_COOKIES_PER_DOMAIN, NULL);
    const char *held = sent(full, "http://d.test/", false, 105);
    expect("link review: the stalest live cookie is kept", strncmp(held, "o0=v; ", 6) == 0, held);
    way_jar_free(one);
    way_jar_free(full);

    // A replacement that expires before a link heard it: the link held the
    // version before, and is told to let it go.
    a = watched(NULL);
    b = way_jar_new();
    cur = 0;
    hear(a, "http://a.test/", false, "login=old", 100);
    link_pass(a, 1, &cur, b, 1, 100);
    way_jar_told(a, cur);
    hear(a, "http://a.test/", false, "login=short; Max-Age=1", 101);
    sent(a, "http://a.test/", false, 103);                     // purged before its tell
    c = link_pass(a, 1, &cur, b, 1, 103);
    expect("link review: an unheard replacement's expiry is told", c.removed == 1, NULL);
    jar_expect("link review: and the receiver holds no older version", b, "http://a.test/", false, 103, "");
    way_jar_free(a);
    way_jar_free(b);

    // A set expired on the way is a removal of the namesake, which the
    // relay tells on.
    a = watched(NULL);
    b = watched(NULL);
    way_jar_t *cj = way_jar_new();
    uint64_t ab = 0, bc = 0;
    hear(a, "http://a.test/", false, "x=old", 100);
    link_pass(a, 1, &ab, b, 1, 100);
    link_pass(b, 2, &bc, cj, 1, 100);
    hear(a, "http://a.test/", false, "x=short; Max-Age=2", 200);
    c = link_pass(a, 1, &ab, b, 1, 205);
    expect("link review: a set expired on the way removes the namesake", c.removed == 1 && c.dropped == 0, NULL);
    c = link_pass(b, 2, &bc, cj, 1, 205);
    expect("link review: and the relay tells it on", c.removed == 1, NULL);
    jar_expect("link review: the far window holds no older version", cj, "http://a.test/", false, 205, "");
    way_jar_free(a);
    way_jar_free(b);
    way_jar_free(cj);
}

// A replacement keeps the receiver's own age for the cookie, as a
// replacement there would (RFC 6265 § 5.3 step 11).
static void cookie_link_ages(void)
{
    way_jar_t *a = watched(NULL), *b = way_jar_new();
    read_into(a, "a.test\tFALSE\t/\tFALSE\t5000\tk\t1\n", 80);
    hear(b, "http://a.test/", false, "j=1", 95);
    read_into(b, "a.test\tFALSE\t/\tFALSE\t5000\tk\t1\n", 100);
    jar_expect("link ages: the receiver's own order", b, "http://a.test/", false, 100, "j=1; k=1");
    hear(a, "http://a.test/", false, "k=2; Max-Age=4000", 110);
    uint64_t cur = 0;
    link_pass(a, 0, &cur, b, 1, 110);
    jar_expect("link ages: a replacement keeps the receiver's age", b, "http://a.test/", false, 110, "j=1; k=2");
    way_jar_free(a);
    way_jar_free(b);
}

// Three windows in a chain, a - b - c: a change reaches every jar and is
// never told back the way it came.
static void cookie_link_chain(void)
{
    way_jar_t *a = watched(NULL), *b = watched(NULL), *c = watched(NULL);
    uint64_t ab = 0, ba = 0, bc = 0, cb = 0, through;
    hear(a, "http://a.test/", false, "x=1", 100);
    expect("link chain: the opener's change reaches the middle", link_pass(a, 1, &ab, b, 1, 100).set == 1, NULL);
    expect("link chain: and the middle's child", link_pass(b, 2, &bc, c, 1, 100).set == 1, NULL);
    size_t n = way_jar_tell(b, ba, 1, s_wire, sizeof(s_wire), &through);
    expect("link chain: never back to the link it came from", n == 0 && through == way_jar_tells(b), NULL);
    ba = through;
    n = way_jar_tell(c, cb, 1, s_wire, sizeof(s_wire), &through);
    expect("link chain: nor from the child back up", n == 0 && through == way_jar_tells(c), NULL);
    cb = through;
    hear(c, "http://a.test/", false, "y=2", 101);
    expect("link chain: the child's change reaches the middle", link_pass(c, 1, &cb, b, 2, 101).set == 1, NULL);
    expect("link chain: and the opener", link_pass(b, 1, &ba, a, 1, 101).set == 1, NULL);
    jar_expect("link chain: the opener holds both", a, "http://a.test/", false, 101, "x=1; y=2");
    n = way_jar_tell(b, bc, 2, s_wire, sizeof(s_wire), &through);
    expect("link chain: the child's change is not told back to it", n == 0, NULL);
    bc = through;

    // A removal travels the same way, and is not told back either.
    hear(a, "http://a.test/", false, "x=0; Max-Age=0", 102);
    expect("link chain: the opener's removal reaches the middle", link_pass(a, 1, &ab, b, 1, 102).removed == 1, NULL);
    n = way_jar_tell(b, ba, 1, s_wire, sizeof(s_wire), &through);
    expect("link chain: a removal is not told back the way it came", n == 0, NULL);
    ba = through;
    expect("link chain: and reaches the child", link_pass(b, 2, &bc, c, 1, 102).removed == 1, NULL);
    jar_expect("link chain: the child lets it go", c, "http://a.test/", false, 102, "y=2");
    way_jar_free(a);
    way_jar_free(b);
    way_jar_free(c);
}

// Told in pieces: each piece within its room, the cursor exact across
// them, every change once.
static void cookie_link_chunks(void)
{
    way_jar_t *a = watched(NULL), *b = watched(NULL);
    char line[64];
    for (int i = 0; i < 40; i++) {
        snprintf(line, sizeof(line), "k%02d=value-%02d", i, i);
        hear(a, "http://a.test/", false, line, 100);
    }
    // A replacement moves the jar's records: the order told is the stamps'.
    hear(a, "http://a.test/", false, "k00=value-new", 100);
    uint64_t cur = 0;
    int pieces = 0, sets = 0, same = 0;
    bool within = true, onward = true;
    while (cur < way_jar_tells(a) && pieces < 100) {
        uint64_t through;
        size_t n = way_jar_tell(a, cur, 0, s_wire, 100, &through);
        within &= n <= 100;
        onward &= through > cur;
        way_jar_applied_t c;
        way_jar_apply(b, s_wire, n, 1, 100, &c);
        sets += c.set;
        same += c.same;
        cur = through;
        pieces++;
    }
    expect("link pieces: more than one, each within its room, each onward", pieces > 1 && within && onward, NULL);
    expect("link pieces: every change once", sets == 40 && same == 0 && way_jar_count(b) == 40, NULL);
    static char big[3100];
    memset(big, 'v', sizeof(big) - 1);
    memcpy(big, "big=", 4);
    hear(a, "http://a.test/", false, big, 101);
    uint64_t through;
    size_t n = way_jar_tell(a, cur, 0, s_wire, 64, &through);
    expect("link pieces: a room no change fits tells nothing and moves nothing", n == 0 && through == cur, NULL);
    n = way_jar_tell(a, cur, 0, s_wire, WAY_JAR_CHANGE_MAX, &through);
    expect("link pieces: WAY_JAR_CHANGE_MAX's room tells it", n > 3000 && through == way_jar_tells(a), NULL);
    way_jar_free(a);
    way_jar_free(b);
}

// What a watch starts with, what a removal costs until told, and the
// jars that tell nothing.
static void cookie_link_watch(void)
{
    static const char kFile[] = "f.test\tFALSE\t/\tFALSE\t5000\tk\t1\nf.test\tFALSE\t/\tFALSE\t5000\tg\t1\n";
    for (int whole = 0; whole < 2; whole++) {
        way_jar_t *a = way_jar_new(), *b = way_jar_new();
        read_into(a, kFile, 100);
        hear(a, "http://f.test/", false, "g=0; Max-Age=0", 100);    // a removal the file has not heard
        hear(a, "http://f.test/", false, "s=session", 100);
        hear(a, "http://f.test/", false, "m=1; Max-Age=500", 100);  // a change it has not heard
        // With `whole`, the window's file holds nothing (`cookies =
        // session`), and the other window has read none of it.
        if (!whole)
            read_into(b, kFile, 100);
        uint64_t before = way_jar_tells(a);
        expect("link watch: a jar starts watching", way_jar_watch(a, whole != 0, 100, NULL, NULL), NULL);
        uint64_t cur = 0;
        way_jar_applied_t c = link_pass(a, 0, &cur, b, 1, 100);
        if (whole) {
            expect("link watch, whole: every cookie, and the removal",
                   c.set == 3 && c.same == 1 && way_jar_count(b) == 3, NULL);
        } else {
            expect("link watch: what the file does not hold, and the removal",
                   c.set == 2 && c.removed == 1 && c.same == 0 && way_jar_count(b) == 3, NULL);
            uint64_t now_tells = way_jar_tells(a);
            expect("link watch: watching again stamps nothing",
                   now_tells > before && way_jar_watch(a, true, 100, NULL, NULL) && way_jar_tells(a) == now_tells,
                   NULL);
        }
        way_jar_free(a);
        way_jar_free(b);
    }

    // The stamps a watch gives ring nothing, and the first change after it
    // rings.
    int rings = 0;
    way_jar_t *ringing = way_jar_new();
    hear(ringing, "http://f.test/", false, "s=session", 100);
    way_jar_watch(ringing, false, 100, count_ring, &rings);
    expect("link watch: the watch's own stamps ring nothing", rings == 0 && way_jar_tells(ringing) == 1, NULL);
    hear(ringing, "http://f.test/", false, "t=1", 100);
    expect("link watch: the first change after it rings", rings == 1, NULL);
    way_jar_free(ringing);

    // A line another window wrote outranks a removal not yet told: it is
    // that window's cookie, newer than this jar's removal once saved.
    way_jar_t *saver = watched(NULL);
    hear(saver, "http://f.test/", false, "w=1; Max-Age=500", 100);
    static char saved_file[1 << 12];
    saved_file[0] = '\0';
    save_window(saver, saved_file, sizeof(saved_file), 100);
    uint64_t heard_saver = way_jar_tells(saver);
    hear(saver, "http://f.test/", false, "w=0; Max-Age=0", 101);
    save_window(saver, saved_file, sizeof(saved_file), 101);
    way_jar_follow(saver, "f.test\tFALSE\t/\tFALSE\t600\tw\t2\n", 29, 102, NULL);
    way_jar_t *peer = way_jar_new();
    hear(peer, "http://f.test/", false, "w=2; Max-Age=498", 102);
    way_jar_applied_t told = link_pass(saver, 0, &heard_saver, peer, 1, 102);
    expect("link watch: a line another window wrote outranks a removal not yet told", told.removed == 0, NULL);
    jar_expect("link watch: the other window keeps it", peer, "http://f.test/", false, 102, "w=2");
    way_jar_free(peer);
    way_jar_free(saver);

    // A removal told is forgotten once every link has heard it.
    way_jar_t *a = watched(NULL);
    hear(a, "http://f.test/", false, "r=1", 100);
    uint64_t heard = way_jar_tells(a);
    hear(a, "http://f.test/", false, "r=0; Max-Age=0", 100);
    uint64_t through;
    size_t with = way_jar_tell(a, heard, 0, s_wire, sizeof(s_wire), &through);
    way_jar_told(a, heard);
    size_t still = way_jar_tell(a, heard, 0, s_wire, sizeof(s_wire), &through);
    way_jar_told(a, through);
    size_t gone = way_jar_tell(a, heard, 0, s_wire, sizeof(s_wire), &through);
    expect("link watch: a removal is kept until every link has heard it", with > 0 && still == with && gone == 0,
           NULL);

    // A jar not watched, and one refusing cookies, tell nothing; a
    // refusing jar drops what it is told.
    way_jar_t *quiet = way_jar_new();
    hear(quiet, "http://f.test/", false, "q=1", 100);
    expect("link watch: a jar not watched tells nothing",
           way_jar_tell(quiet, 0, 0, s_wire, sizeof(s_wire), &through) == 0 && through == 0 &&
               way_jar_tells(quiet) == 0,
           NULL);
    hear(a, "http://f.test/", false, "t=1", 101);
    way_jar_refuse(a, true);
    expect("link watch: a jar refusing cookies tells nothing, and is through",
           way_jar_tell(a, heard, 0, s_wire, sizeof(s_wire), &through) == 0 && through == way_jar_tells(a), NULL);
    way_jar_refuse(a, false);
    way_jar_unwatch(a);
    expect("link watch: unwatched, nothing is told",
           way_jar_tell(a, 0, 0, s_wire, sizeof(s_wire), &through) == 0 && through == 0, NULL);
    way_jar_t *teller = watched(NULL);
    hear(teller, "http://f.test/", false, "u=1", 102);
    way_jar_refuse(quiet, true);
    uint64_t cur = 0;
    way_jar_applied_t c = link_pass(teller, 0, &cur, quiet, 1, 102);
    way_jar_refuse(quiet, false);
    expect("link watch: a refusing jar drops what it is told", c.dropped == 1 && c.set == 0, NULL);
    jar_expect("link watch: and holds what it held", quiet, "http://f.test/", false, 102, "q=1");
    way_jar_free(teller);
    way_jar_free(quiet);
    way_jar_free(a);
}

// One change in the format, its fields as given, so a test can break any.
static size_t enc_text(uint8_t *at, const char *s, size_t n)
{
    at[0] = (uint8_t)n;
    at[1] = (uint8_t)(n >> 8);
    memcpy(at + 2, s, n);
    return 2 + n;
}

static size_t enc_i64(uint8_t *at, int64_t v)
{
    for (int i = 0; i < 8; i++)
        at[i] = (uint8_t)((uint64_t)v >> (8 * i));
    return 8;
}

typedef struct {
    uint8_t op;
    const char *name, *value, *domain, *path;
    size_t nlen, vlen, dlen, plen;
    uint8_t flags, same_site;
} enc_t;

static size_t enc(uint8_t *out, const enc_t *e)
{
    size_t at = 0;
    out[at++] = e->op;
    at += enc_text(out + at, e->name, e->nlen);
    if (e->op != 1)
        at += enc_text(out + at, e->value, e->vlen);
    at += enc_text(out + at, e->domain, e->dlen);
    at += enc_text(out + at, e->path, e->plen);
    out[at++] = e->flags;
    if (e->op != 1) {
        out[at++] = e->same_site;
        at += enc_i64(out + at, 5000);
        at += enc_i64(out + at, 90);
    }
    return at;
}

// Every rule of the format refuses the whole record, a good change ahead
// of the bad one included, with nothing changed.
static void cookie_link_format(void)
{
    static char longer[OS64_URL_PATH_MAX + 1], name[WAY_COOKIE_BYTES_MAX + 1];
    memset(longer, 'a', sizeof(longer));
    longer[0] = '/';
    memset(name, 'n', sizeof(name));
    const enc_t good = {0, "new", "1", "a.test", "/", 3, 1, 6, 1, 1, 0};
    struct {
        const char *why;
        enc_t e;
    } bad[] = {
        {"an op past the two", {2, "n", "1", "a.test", "/", 1, 1, 6, 1, 1, 0}},
        {"a set with no name nor value", {0, "", "", "a.test", "/", 0, 0, 6, 1, 1, 0}},
        {"a name and value past the cookie's bytes", {0, name, "1", "a.test", "/", WAY_COOKIE_BYTES_MAX, 1, 6, 1, 1, 0}},
        {"a control byte in the name", {0, "n\x01", "1", "a.test", "/", 2, 1, 6, 1, 1, 0}},
        {"a delete byte in the value", {0, "n", "1\x7f", "a.test", "/", 1, 2, 6, 1, 1, 0}},
        {"an empty domain", {0, "n", "1", "", "/", 1, 1, 0, 1, 1, 0}},
        {"a domain past a host's length", {0, "n", "1", longer, "/", 1, 1, OS64_URL_HOST_MAX, 1, 1, 0}},
        {"a control byte in the domain", {0, "n", "1", "a\x01test", "/", 1, 1, 6, 1, 1, 0}},
        {"an empty path", {0, "n", "1", "a.test", "", 1, 1, 6, 0, 1, 0}},
        {"a path not from /", {0, "n", "1", "a.test", "x", 1, 1, 6, 1, 1, 0}},
        {"a NUL in the path", {0, "n", "1", "a.test", "/a\0b", 1, 1, 6, 4, 1, 0}},
        {"a path past a path's length", {0, "n", "1", "a.test", longer, 1, 1, 6, OS64_URL_PATH_MAX, 1, 0}},
        {"a set's flag past the three", {0, "n", "1", "a.test", "/", 1, 1, 6, 1, 8, 0}},
        {"a removal's flag past host-only", {1, "n", NULL, "a.test", "/", 1, 0, 6, 1, 2, 0}},
        {"a SameSite past the four", {0, "n", "1", "a.test", "/", 1, 1, 6, 1, 1, 4}},
    };
    static uint8_t record[2 * WAY_JAR_CHANGE_MAX + 64];
    way_jar_t *b = way_jar_new();
    hear(b, "http://a.test/", false, "keep=1", 80);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        size_t n = enc(record, &good);
        n += enc(record + n, &bad[i].e);
        char why[160];
        snprintf(why, sizeof(why), "link format: %s refuses the record", bad[i].why);
        expect(why, !way_jar_apply(b, record, n, 1, 100, NULL) && way_jar_tell_changes(record, n) == -1, NULL);
    }
    // The longest of each field is taken.
    enc_t edge = {0, name, "", "a.test", longer, WAY_COOKIE_BYTES_MAX, 0, 6, OS64_URL_PATH_MAX - 1, 1, 3};
    way_jar_t *scratch = way_jar_new();
    expect("link format: the longest name, value and path are taken",
           way_jar_apply(scratch, record, enc(record, &edge), 1, 100, NULL) && way_jar_count(scratch) == 1, NULL);
    edge = (enc_t){1, "", NULL, longer + 1, "/", 0, 0, OS64_URL_HOST_MAX - 1, 1, 1, 0};
    expect("link format: a removal with an empty name and the longest domain is taken",
           way_jar_apply(scratch, record, enc(record, &edge), 1, 100, NULL), NULL);
    way_jar_free(scratch);
    // Cut anywhere, or with a byte left over.
    size_t first = enc(record, &good);
    size_t n = first + enc(record + first, &(enc_t){1, "keep", NULL, "a.test", "/", 4, 0, 6, 1, 1, 0});
    bool cut_refused = true;
    for (size_t cut = 1; cut < n; cut++)
        if (cut != first)                   // the first change alone is a whole record
            cut_refused &= !way_jar_apply(b, record, cut, 1, 100, NULL) && way_jar_tell_changes(record, cut) == -1;
    expect("link format: a record cut inside a change refuses it", cut_refused, NULL);
    expect("link format: a whole record's changes are counted", way_jar_tell_changes(record, n) == 2 &&
           way_jar_tell_changes(record, first) == 1 && way_jar_tell_changes(record, 0) == 0, NULL);
    record[n] = 0;
    expect("link format: a byte left over refuses the record", !way_jar_apply(b, record, n + 1, 1, 100, NULL) &&
           way_jar_tell_changes(record, n + 1) == -1, NULL);
    expect("link format: a change from no link is refused", !way_jar_apply(b, record, n, 0, 100, NULL), NULL);
    jar_expect("link format: nothing a refused record held was applied", b, "http://a.test/", false, 100, "keep=1");
    way_jar_applied_t c;
    expect("link format: the whole record applies", way_jar_apply(b, record, n, 1, 100, &c) && c.set == 1 &&
           c.removed == 1, NULL);
    jar_expect("link format: and is applied", b, "http://a.test/", false, 100, "new=1");
    way_jar_free(b);
}

// Every allocation of watching, telling, applying and clearing failed in
// turn: nothing leaks or crashes.
static void cookie_link_memory(void)
{
    for (size_t k = 1; k < 64; k++) {
        size_t before = live;
        allocations = 0;
        fail_at = k;
        way_jar_t *a = way_jar_new(), *b = way_jar_new();
        if (a != NULL && b != NULL) {
            hear(a, "http://f.test/", false, "g=1; Max-Age=100", 10);
            hear(a, "http://f.test/", false, "g=0; Max-Age=0", 10);
            way_jar_watch(a, false, 10, NULL, NULL);
            way_jar_watch(b, false, 10, NULL, NULL);
            hear(a, "http://f.test/", false, "x=1; Max-Age=100", 11);
            hear(a, "http://f.test/", false, "s=1", 11);
            hear(a, "http://f.test/", false, "y=1", 11);
            hear(a, "http://f.test/", false, "y=0; Max-Age=0", 11);
            uint64_t through;
            size_t n = way_jar_tell(a, 0, 0, s_wire, sizeof(s_wire), &through);
            way_jar_apply(b, s_wire, n, 1, 12, NULL);
            way_jar_told(a, through);
            way_jar_clear(a);
            n = way_jar_tell(a, through, 0, s_wire, sizeof(s_wire), &through);
            way_jar_apply(b, s_wire, n, 1, 12, NULL);
            way_jar_unwatch(a);
        }
        fail_at = 0;
        way_jar_free(a);
        way_jar_free(b);
        expect("link sweep: a failed allocation leaks nothing", live == before, NULL);
    }
}

// THE RING AT EVERY RELEASE: a stamp made on a path that looks like a read
// still rings the page. Each case tells first, so the change it makes is
// the first since a tell, which owes exactly one ring.
static void cookie_link_rings(void)
{
    int rings = 0;
    uint64_t through;
    way_jar_t *a = watched(&rings);
    hear(a, "http://a.test/", false, "short=1; Max-Age=1", 100);
    (void)way_jar_tell(a, 0, 0, s_wire, sizeof(s_wire), &through);
    int before = rings;
    sent(a, "http://a.test/", false, 105);
    expect("link rings: an expiry a request's cookies purged is stamped and rings once",
           rings == before + 1 && way_jar_tells(a) > through, NULL);
    (void)way_jar_tell(a, through, 0, s_wire, sizeof(s_wire), &through);
    hear(a, "http://a.test/", false, "short=2; Max-Age=1", 105);
    (void)way_jar_tell(a, through, 0, s_wire, sizeof(s_wire), &through);
    before = rings;
    script_read(a, "http://a.test/", false, 110);
    expect("link rings: and one a script's read purged", rings == before + 1 && way_jar_tells(a) > through, NULL);
    way_jar_free(a);

    // A hear refused (a plain-http cookie shadowing a secure one) after
    // its purge stamped an expiry.
    rings = 0;
    a = watched(&rings);
    hear(a, "https://a.test/", true, "sec=1; Secure", 100);
    hear(a, "http://a.test/", false, "short=1; Max-Age=1", 100);
    (void)way_jar_tell(a, 0, 0, s_wire, sizeof(s_wire), &through);
    before = rings;
    hear(a, "http://a.test/", false, "sec=2", 105);
    expect("link rings: a refused hear's purge rings once", rings == before + 1 && way_jar_tells(a) > through, NULL);
    expect("link rings: and the secure cookie stands", strcmp(sent(a, "https://a.test/", true, 105), "sec=1") == 0,
           NULL);
    way_jar_free(a);

    // The file followed into a jar at its limit: the cookie the limit lets
    // go under the overlay's two locks is stamped, and rings.
    char url[64], line[64];
    rings = 0;
    a = watched(&rings);
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN; i++) {
        snprintf(url, sizeof(url), "http://d.test/p%d/x", i);
        snprintf(line, sizeof(line), "c%d=v; Path=/p%d", i, i);
        hear(a, url, false, line, 100);
    }
    (void)way_jar_tell(a, 0, 0, s_wire, sizeof(s_wire), &through);
    way_jar_t *file = way_jar_new();
    hear(file, "http://d.test/", false, "kept=1; Max-Age=3600", 101);
    before = rings;
    expect("link rings: the overlay lays the file's cookie in",
           way_jar_overlay(a, file, way_jar_changes(file), 101) && way_jar_count(a) == WAY_COOKIES_PER_DOMAIN, NULL);
    expect("link rings: the limit's removal under the overlay rings once",
           rings == before + 1 && way_jar_tells(a) > through, NULL);
    way_jar_free(file);
    way_jar_free(a);
}

static void cookie_links(void)
{
    cookie_link_round_trip();
    cookie_link_limits();
    cookie_link_review();
    cookie_link_rings();
    cookie_link_ages();
    cookie_link_chain();
    cookie_link_chunks();
    cookie_link_watch();
    cookie_link_format();
    cookie_link_memory();
}

static void cookie_link_interleavings(void)
{
    static char file[1 << 14];
    static const char kLineV1[] = "w.test\tFALSE\t/\tFALSE\t9000\tx\tv1\n";

    // (a) One change numbered in both windows, each then saving, in both
    // orders: the file and both jars end at the change.
    for (int order = 0; order < 2; order++) {
        file[0] = '\0';
        way_jar_t *a = way_jar_new(), *b = way_jar_new();
        hear(a, "http://w.test/", false, "x=v1; Max-Age=5000", 100);
        hear(b, "http://w.test/", false, "x=v1; Max-Age=5000", 100);
        save_window(order == 0 ? a : b, file, sizeof(file), 101);
        save_window(order == 0 ? b : a, file, sizeof(file), 102);
        expect(order == 0 ? "link: numbered in both, the opener saving first, the file holds it"
                          : "link: numbered in both, the opened window saving first, the file holds it",
               strstr(file, "\tx\tv1\n") != NULL, file);
        jar_expect("link: numbered in both, the first jar holds it", a, "http://w.test/", false, 103, "x=v1");
        jar_expect("link: numbered in both, the second jar holds it", b, "http://w.test/", false, 103, "x=v1");
        way_jar_free(a);
        way_jar_free(b);
    }

    // (a') THE RACE THE ORDER AROUND A SAVE LEAVES (jar.h; DEBTS.md, a
    // cookie changed twice within a second): the sender told its next
    // change before it saved, as the order asks, but the receiver saves
    // before that change has arrived. The receiver writes the change it
    // holds over the newer one the sender saved, the sender, following the
    // file, takes the older value back, and the receiver's next save puts
    // the newer back. This is what the code does, kept as the row's record.
    {
        file[0] = '\0';
        way_jar_t *a = watched(NULL), *b = watched(NULL);
        uint64_t ab = 0, through;
        hear(a, "http://w.test/", false, "x=v1; Max-Age=5000", 100);
        link_pass(a, 1, &ab, b, 1, 100);                                  // applied, numbered
        save_window(a, file, sizeof(file), 101);
        hear(a, "http://w.test/", false, "x=v2; Max-Age=5000", 102);
        static uint8_t on_the_pipe[256];
        size_t n = way_jar_tell(a, ab, 1, on_the_pipe, sizeof(on_the_pipe), &through);   // told before a's save
        ab = through;
        save_window(a, file, sizeof(file), 103);
        save_window(b, file, sizeof(file), 103);                          // v2 not yet applied in b
        expect("link race: the receiver's save writes the older value over the newer",
               strstr(file, "\tx\tv1\n") != NULL, file);
        way_jar_follow(a, file, strlen(file), 104, NULL);                // a's look before a navigation
        jar_expect("link race: the sender, following, takes the older value back", a, "http://w.test/", false, 104,
                   "x=v1");
        way_jar_apply(b, on_the_pipe, n, 1, 105, NULL);                  // v2 arrives, numbered
        save_window(b, file, sizeof(file), 106);
        way_jar_follow(a, file, strlen(file), 106, NULL);
        jar_expect("link race: the receiver's next save puts the newer back", a, "http://w.test/", false, 106,
                   "x=v2");
        way_jar_free(a);
        way_jar_free(b);
    }

    // (a'+) The order around a save kept: the sender tells before it saves
    // and the receiver applies before it saves. Whichever saves first, the
    // file and both jars end at the newer value.
    for (int order = 0; order < 2; order++) {
        file[0] = '\0';
        way_jar_t *a = watched(NULL), *b = watched(NULL);
        uint64_t ab = 0;
        hear(a, "http://w.test/", false, "x=v1; Max-Age=5000", 100);
        link_pass(a, 1, &ab, b, 1, 100);
        save_window(a, file, sizeof(file), 101);
        save_window(b, file, sizeof(file), 101);
        hear(a, "http://w.test/", false, "x=v2; Max-Age=5000", 102);
        link_pass(a, 1, &ab, b, 1, 102);                                  // told, then applied, before either saves
        save_window(order == 0 ? a : b, file, sizeof(file), 103);
        save_window(order == 0 ? b : a, file, sizeof(file), 103);
        expect(order == 0 ? "link order: the sender saving first, the file holds the newer"
                          : "link order: the receiver saving first, the file holds the newer",
               strstr(file, "\tx\tv2\n") != NULL, file);
        way_jar_follow(a, file, strlen(file), 104, NULL);
        way_jar_follow(b, file, strlen(file), 104, NULL);
        jar_expect("link order: the sender holds the newer", a, "http://w.test/", false, 104, "x=v2");
        jar_expect("link order: the receiver holds the newer", b, "http://w.test/", false, 104, "x=v2");
        way_jar_free(a);
        way_jar_free(b);
    }

    // (a'') Unnumbered: the sender saved an older value and has not yet
    // saved its newer one (its writes are a second apart); the receiver,
    // which applied the newer, follows the file at its next navigation and
    // takes the older value back.
    {
        file[0] = '\0';
        way_jar_t *a = way_jar_new(), *b = way_jar_new();
        hear(a, "http://w.test/", false, "x=v0; Max-Age=5000", 100);
        save_window(a, file, sizeof(file), 100);                          // the file: v0
        hear(a, "http://w.test/", false, "x=v1; Max-Age=5000", 100);     // saved a second later
        way_jar_read(b, kLineV1, sizeof(kLineV1) - 1, 100, NULL);        // applied, unnumbered
        way_jar_follow(b, file, strlen(file), 100, NULL);                // b's look before a navigation
        jar_expect("link, unnumbered: the receiver, following, takes the older value back", b, "http://w.test/",
                   false, 100, "x=v0");
        // way_jar_apply numbers what it applies, as hear does.
        way_jar_t *watching = watched(NULL), *c = way_jar_new();
        uint64_t cur = 0;
        hear(watching, "http://w.test/", false, "x=v1; Max-Age=5000", 100);
        link_pass(watching, 0, &cur, c, 1, 100);
        way_jar_follow(c, file, strlen(file), 100, NULL);
        jar_expect("link, numbered: the receiver, following, keeps the newer", c, "http://w.test/", false, 100,
                   "x=v1");
        way_jar_free(watching);
        way_jar_free(a);
        way_jar_free(b);
        way_jar_free(c);
    }

    // (b) `cookies = session` empties the file as a window leaves
    // (cookies.c yonder_cookies_flush). A window in the same mode never
    // follows the file, so nothing it holds goes; a window that has been
    // switched to `on` since follows the emptied file and lets go every
    // kept cookie it has saved, one a link told it among them.
    {
        way_jar_t *a = way_jar_new(), *none = way_jar_new();
        hear(a, "http://w.test/", false, "x=v1; Max-Age=5000", 100);     // applied, numbered
        hear(a, "http://w.test/", false, "s=session", 100);
        file[0] = '\0';
        save_window(a, file, sizeof(file), 101);                          // a saved it while `on`
        size_t len;
        char *empty = way_jar_text(none, 102, &len);                      // the leaving window's flush
        snprintf(file, sizeof(file), "%s", empty);
        os64_free(empty);
        jar_expect("link, session: a window that does not follow keeps what it holds", a, "http://w.test/", false,
                   102, "x=v1; s=session");
        way_jar_follow(a, file, strlen(file), 103, NULL);
        jar_expect("link, session: a window switched to on loses its saved kept cookies to the emptied file", a,
                   "http://w.test/", false, 103, "s=session");
        way_jar_free(a);
        way_jar_free(none);
    }
}

static void cookie_switch(void)
{
    way_jar_t *jar = way_jar_new();
    hear(jar, "http://o.test/", false, "a=1; Max-Age=100", 10);
    expect("refusing: a new jar does not", !way_jar_refusing(jar), NULL);
    way_jar_refuse(jar, true);
    expect("refusing: says so once off", way_jar_refusing(jar) && way_jar_refusing(NULL), NULL);
    hear(jar, "http://o.test/", false, "b=2; Max-Age=100", 11);
    jar_expect("off: nothing sent", jar, "http://o.test/", false, 12, "");
    way_jar_read(jar, "o.test\tFALSE\t/\tFALSE\t500\tc\t3\n", 29, 12, NULL);
    way_jar_refuse(jar, false);
    expect("refusing: and not once on again", !way_jar_refusing(jar), NULL);
    jar_expect("off: nothing heard nor read while it was", jar, "http://o.test/", false, 13, "a=1");
    hear(jar, "http://o.test/", false, "b=2; Max-Age=100", 14);
    hear(jar, "http://o.test/", false, "a=gone; Max-Age=0", 15);
    way_jar_clear(jar);
    expect("clear: every cookie gone", way_jar_count(jar) == 0 && strstr(file_of(jar, 16), "\t") == NULL, NULL);
    way_jar_t *merged = way_jar_new();
    way_jar_read(merged, "o.test\tFALSE\t/\tFALSE\t500\tb\t2\n", 29, 16, NULL);
    way_jar_overlay(merged, jar, way_jar_changes(jar), 16);
    expect("clear: and no change left to lay over a file", way_jar_count(merged) == 1, NULL);
    way_jar_free(merged);
    way_jar_free(jar);

    // A change made after the number a save took stays owed after it.
    jar = way_jar_new();
    hear(jar, "http://o.test/", false, "a=1; Max-Age=100", 20);
    uint64_t through = way_jar_changes(jar);
    hear(jar, "http://o.test/", false, "b=2; Max-Age=100", 21);
    way_jar_saved(jar, through);
    merged = way_jar_new();
    way_jar_overlay(merged, jar, way_jar_changes(jar), 22);
    expect("saved: a change after the save's number stays owed", way_jar_count(merged) == 1 &&
           strcmp(sent(merged, "http://o.test/", false, 22), "b=2") == 0, NULL);
    way_jar_free(merged);
    way_jar_free(jar);

    // A follow that ran short of memory loses nothing: the cookie it could
    // not replace stays as it was, and the one it did not reach stays.
    static const char kTwo[] = "f.test\tFALSE\t/\tFALSE\t500\ta\t1\nf.test\tFALSE\t/\tFALSE\t500\tb\t2\n";
    jar = way_jar_new();
    way_jar_follow(jar, kTwo, sizeof(kTwo) - 1, 10, NULL);
    allocations = 0;
    fail_at = 2;                        // the line's buffer, then the first cookie's block
    way_jar_read_t short_read;
    way_jar_follow(jar, kTwo, sizeof(kTwo) - 1, 10, &short_read);
    fail_at = 0;
    expect("follow: short of memory, nothing is lost", short_read.short_of_memory &&
           strcmp(sent(jar, "http://f.test/", false, 11), "a=1; b=2") == 0, sent(jar, "http://f.test/", false, 11));
    way_jar_free(jar);

    // Every allocation of following a file, changing, laying over and
    // writing failed in turn, and from there on: nothing leaks or crashes,
    // and a follow short of memory lets nothing go.
    static const char kFile[] = "f.test\tFALSE\t/\tFALSE\t500\ta\t1\nf.test\tFALSE\t/\tFALSE\t500\tb\t2\n";
    for (size_t k = 1; k < 48; k++) {
        size_t before = live;
        allocations = 0;
        fail_at = k;
        way_jar_t *j = way_jar_new(), *m = way_jar_new();
        if (j != NULL && m != NULL) {
            way_jar_follow(j, kFile, sizeof(kFile) - 1, 10, NULL);
            hear(j, "http://f.test/", false, "c=3; Max-Age=100", 11);
            hear(j, "http://f.test/", false, "a=gone; Max-Age=0", 12);
            way_jar_follow(j, "", 0, 12, NULL);
            way_jar_overlay(m, j, way_jar_changes(j), 13);
            size_t len;
            char *t = way_jar_text(m, 13, &len);
            os64_free(t);
        }
        fail_at = 0;
        way_jar_free(j);
        way_jar_free(m);
        expect("sweep: a failed allocation in the file's work leaks nothing", live == before, NULL);
    }
}

// The file's edges a cold read found, each with the input that broke it.
static void cookie_file_edges(void)
{
    static char file[1 << 14];
    static const char kOld[] = "s.test\tFALSE\t/\tFALSE\t9000\tsid\told\n";

    // A session cookie set twice in a kept one's place before a save: the
    // second is a change too, so the file's old line does not come back.
    way_jar_t *a = way_jar_new();
    snprintf(file, sizeof(file), "%s", kOld);
    way_jar_read(a, file, strlen(file), 100, NULL);
    hear(a, "http://s.test/", false, "sid=new", 110);
    hear(a, "http://s.test/", false, "sid=newer", 111);
    save_window(a, file, sizeof(file), 112);
    expect("edges: a session cookie set again over a kept one keeps the file's line out",
           strstr(file, "\tsid\t") == NULL, file);
    jar_expect("edges: and the window sends the newest", a, "http://s.test/", false, 113, "sid=newer");
    way_jar_free(a);
    // ...and a log out after it is one too.
    a = way_jar_new();
    snprintf(file, sizeof(file), "%s", kOld);
    way_jar_read(a, file, strlen(file), 100, NULL);
    hear(a, "http://s.test/", false, "sid=new", 110);
    hear(a, "http://s.test/", false, "sid=; Max-Age=0", 111);
    save_window(a, file, sizeof(file), 112);
    expect("edges: a log out after a session cookie leaves the file", strstr(file, "\tsid\t") == NULL, file);
    jar_expect("edges: and is not undone", a, "http://s.test/", false, 113, "");
    way_jar_free(a);

    // A kept cookie no line can hold is not written, and a save does not
    // let it go: a tab in its value. A single label's Domain from that
    // host is a host-only cookie, which a line holds.
    a = way_jar_new();
    hear(a, "http://t.test/", false, "t=x\ty; Max-Age=3600", 100);
    hear(a, "http://intranet/", false, "s=1; Domain=intranet; Max-Age=3600", 100);
    file[0] = '\0';
    save_window(a, file, sizeof(file), 101);
    expect("edges: the tab's is not written", strstr(file, "x\ty") == NULL, file);
    expect("edges: the single label's is written host-only", strstr(file, "\nintranet\tFALSE\t/\tFALSE\t") != NULL,
           file);
    jar_expect("edges: the tab's lasts as long as the window", a, "http://t.test/", false, 102, "t=x\ty");
    jar_expect("edges: the single label's too", a, "http://intranet/", false, 102, "s=1");
    way_jar_free(a);

    // A cookie a save adds to the file is the file's newest: after two
    // restarts, the budget's newest-first cut still keeps the login.
    a = way_jar_new();
    hear(a, "http://o.test/", false, "old1=1; Max-Age=5000", 100);
    hear(a, "http://o.test/", false, "old2=1; Max-Age=5000", 101);
    file[0] = '\0';
    save_window(a, file, sizeof(file), 102);
    way_jar_free(a);
    a = way_jar_new();
    way_jar_read(a, file, strlen(file), 200, NULL);
    hear(a, "http://o.test/", false, "login=1; Max-Age=5000", 210);
    save_window(a, file, sizeof(file), 211);
    way_jar_free(a);
    expect("edges: a cookie a save adds is the file's last line", strstr(file, "\told2\t") != NULL &&
           strstr(file, "\told2\t") < strstr(file, "\tlogin\t"), file);
    a = way_jar_new();
    way_jar_read(a, file, strlen(file), 300, NULL);
    os64_url_t to = url_of("http://o.test/");
    char out[8];                        // room for "login=1" alone
    int32_t left = 0;
    way_jar_cookies(a, &to, false, 300, out, sizeof(out), &left);
    expect("edges: after a restart the cut still keeps the newest", strcmp(out, "login=1") == 0 && left == 2, out);
    way_jar_free(a);

    // An overlay that runs out of memory says so, and is no text to write.
    a = way_jar_new();
    way_jar_t *m = way_jar_new();
    hear(a, "http://o.test/", false, "c=3; Max-Age=100", 10);
    allocations = 0;
    fail_at = 2;                        // after the age order's index: the new cookie's block in `m`
    bool whole = way_jar_overlay(m, a, way_jar_changes(a), 11);
    fail_at = 0;
    expect("edges: an overlay short of memory answers false", !whole && way_jar_count(m) == 0, NULL);
    expect("edges: and one that is not, true", way_jar_overlay(m, a, way_jar_changes(a), 11) &&
           way_jar_count(m) == 1, NULL);
    expect("edges: a jar laid over itself is refused", !way_jar_overlay(a, a, way_jar_changes(a), 11), NULL);
    way_jar_free(m);
    way_jar_free(a);

    // A kept cookie replaced by a brief one that expires before the save:
    // the file is told the old line is gone, so it does not come back.
    a = way_jar_new();
    snprintf(file, sizeof(file), "%s", kOld);
    way_jar_read(a, file, strlen(file), 100, NULL);
    hear(a, "http://s.test/", false, "sid=brief; Max-Age=1", 110);
    jar_expect("edges: the brief one is sent while it lasts", a, "http://s.test/", false, 110, "sid=brief");
    jar_expect("edges: and not once it has expired", a, "http://s.test/", false, 112, "");
    save_window(a, file, sizeof(file), 113);
    expect("edges: an expired replacement takes the old line out of the file", strstr(file, "\tsid\t") == NULL, file);
    jar_expect("edges: and the old value does not come back", a, "http://s.test/", false, 114, "");
    way_jar_free(a);

    // A save lays new cookies in by age, not by where the jar holds them:
    // a deletion moves the newest into an older one's slot.
    a = way_jar_new();
    hear(a, "http://o.test/", false, "filler=1; Max-Age=5000", 100);
    hear(a, "http://o.test/", false, "older=1; Max-Age=5000", 101);
    hear(a, "http://o.test/", false, "login=1; Max-Age=5000", 102);
    hear(a, "http://o.test/", false, "filler=; Max-Age=0", 103);
    file[0] = '\0';
    save_window(a, file, sizeof(file), 104);
    way_jar_free(a);
    expect("edges: the file keeps them oldest first after a deletion", strstr(file, "\tolder\t") != NULL &&
           strstr(file, "\tolder\t") < strstr(file, "\tlogin\t"), file);
    a = way_jar_new();
    way_jar_read(a, file, strlen(file), 200, NULL);
    way_jar_cookies(a, &to, false, 200, out, sizeof(out), &left);
    expect("edges: and a restart's cut keeps the login", strcmp(out, "login=1") == 0 && left == 1, out);
    way_jar_free(a);

    // A domain at its limit in use, and the file replacing one of its
    // cookies with a login another window set: following keeps the login.
    static char full[WAY_COOKIES_PER_DOMAIN * 64];
    size_t fn = 0;
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN; i++)
        fn += (size_t)snprintf(full + fn, sizeof(full) - fn, "f.test\tFALSE\t/\tFALSE\t9000\tc%d\t1\n", i);
    a = way_jar_new();
    way_jar_read(a, full, fn, 100, NULL);
    (void)sent(a, "http://f.test/", false, 100);
    (void)sent(a, "http://f.test/", false, 100);    // each used since: none ties a new one's 0
    char *swap = strstr(full, "\tc0\t1\n");
    memcpy(swap, "\tzz\t", 4);                  // c0's line now names zz, another window's login
    way_jar_follow(a, full, fn, 101, NULL);
    expect("edges: a following at a domain's limit keeps the login another window set",
           way_jar_count(a) == WAY_COOKIES_PER_DOMAIN && strstr(sent(a, "http://f.test/", false, 101), "zz=1") != NULL &&
               strstr(sent(a, "http://f.test/", false, 101), "c0=") == NULL, NULL);
    way_jar_free(a);

    // A kept cookie the jar lets go at its limit leaves the file too: a
    // following does not bring it back to push out another.
    a = way_jar_new();
    for (int i = 0; i < WAY_COOKIES_PER_DOMAIN; i++) {
        char line[32];
        snprintf(line, sizeof(line), "c%d=1; Max-Age=8000", i);
        hear(a, "http://f.test/", false, line, 100);
    }
    // Set again, c0..c89 are used since; c90 is the one used longest ago,
    // and not the file's first line, which a merge's own limit would take.
    for (int i = 0; i < 90; i++) {
        char line[32];
        snprintf(line, sizeof(line), "c%d=2; Max-Age=8000", i);
        hear(a, "http://f.test/", false, line, 100);
    }
    static char big[WAY_COOKIES_PER_DOMAIN * 64 + 4096];
    big[0] = '\0';
    save_window(a, big, sizeof(big), 101);
    hear(a, "http://f.test/", false, "late=1; Max-Age=8000", 102);     // c90 goes
    save_window(a, big, sizeof(big), 103);
    expect("edges: a cookie let go at the limit leaves the file", strstr(big, "\tc90\t") == NULL &&
           strstr(big, "\tc0\t2\n") != NULL && strstr(big, "\tlate\t") != NULL, NULL);
    const char *after = sent(a, "http://f.test/", false, 104);
    expect("edges: and the window neither takes it back nor loses another for it",
           strstr(after, "c90=") == NULL && strstr(after, "c0=2") != NULL && strstr(after, "late=1") != NULL, after);
    way_jar_free(a);

    // A name or value with white space at an end is no Set-Cookie's.
    static const char kPadded[] = "p.test\tFALSE\t/\tFALSE\t5000\t sid \tv\n"
                                  "p.test\tFALSE\t/\tFALSE\t5000\tsid\t v2\n"
                                  "p.test\tFALSE\t/\tFALSE\t5000\tin side\tv 3\n";
    a = way_jar_new();
    way_jar_read_t r;
    way_jar_read(a, kPadded, sizeof(kPadded) - 1, 100, &r);
    expect("edges: padding at an end is refused, inside it is not", r.read == 1 && r.refused == 2, NULL);
    jar_expect("edges: what was read", a, "http://p.test/", false, 100, "in side=v 3");
    way_jar_free(a);
}

static void jar_cases(void)
{
    cookie_file_round_trip();
    cookie_file_hostile();
    cookie_file_two_windows();
    cookie_link_interleavings();
    cookie_links();
    cookie_file_edges();
    cookie_switch();
    cookie_scripts();
    cookie_dates();
    cookie_scope();
    cookie_suffixes();
    cookie_security();
    cookie_lifetimes();
    cookie_text();
    cookie_order_and_room();
    cookie_budget();
    referrers();
}
