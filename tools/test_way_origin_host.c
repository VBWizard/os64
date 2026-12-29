// test_way_origin_host.c — libway's origins and CORS (way/origin.h) on the
// host, under the sanitizers: one case per sentence of the Fetch Standard
// that origin.c applies (MODERN_WEB.md § Slice 2's origins and CORS; the
// numbers in the names are that design's host-case list), the lines a hop
// says about who is asking (Fetch Metadata, Upgrade-Insecure-Requests, a
// preset's identity), then every allocation failed in turn. origin.c is
// pure, so nothing here dials.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "file_askers.h"
#include "way/origin.h"

// ── Allocation, and failing it on purpose ───────────────────────────────

static size_t allocations, fail_at, live;

void *os64_malloc(size_t size)
{
    allocations++;
    if (fail_at != 0 && allocations >= fail_at)
        return NULL;
    void *at = malloc(size != 0 ? size : 1);
    if (at != NULL)
        live++;
    return at;
}

void *os64_calloc(size_t count, size_t size)
{
    void *at = os64_malloc(count * size);
    if (at != NULL)
        memset(at, 0, count * size);
    return at;
}

void os64_free(void *ptr)
{
    if (ptr != NULL)
        live--;
    free(ptr);
}

// The cache's lock yields under contention; one thread never contends.
void os64_yield(void)
{
}

// libos64's printf family is linked for os64_snprintf; nothing here prints
// through it.
int64_t os64_write(int32_t handle, const void *buf, size_t len)
{
    (void)handle;
    (void)buf;
    return (int64_t)len;
}

static int checks, failures;

static void expect(const char *name, bool ok, const char *detail)
{
    checks++;
    if (!ok) {
        failures++;
        fprintf(stderr, "FAIL %s%s%s\n", name, detail != NULL ? ": " : "", detail != NULL ? detail : "");
    }
}

static void expect_text(const char *name, const char *got, const char *want)
{
    char detail[600];
    snprintf(detail, sizeof(detail), "got \"%s\", want \"%s\"", got, want);
    expect(name, strcmp(got, want) == 0, detail);
}

// ── Requests and responses ──────────────────────────────────────────────

// A request from the page at `page` (its origin an opaque one, identity 7,
// when it is not a tuple), for `url`, with author headers `headers`.
typedef struct {
    way_request_t r;
    char headers[2048];
} Req;

static void req(Req *q, const char *page, way_mode_t mode, way_credentials_t cred, const char *method,
                const char *headers, const char *url)
{
    memset(q, 0, sizeof(*q));
    way_origin_of(page, 7, &q->r.origin);
    q->r.mode = mode;
    q->r.credentials = cred;
    snprintf(q->r.method, sizeof(q->r.method), "%s", method);
    way_method_normalize(q->r.method);
    snprintf(q->headers, sizeof(q->headers), "%s", headers != NULL ? headers : "");
    q->r.headers = q->headers;
    q->r.headers_len = strlen(q->headers);
    way_request_start(&q->r, url);
}

static way_response_t resp(int32_t status, const char *headers)
{
    way_response_t r = {status, headers, strlen(headers), NULL, 0};
    return r;
}

static way_response_t resp_omitting(int32_t status, const char *headers, const char *omitted)
{
    way_response_t r = {status, headers, strlen(headers), omitted, strlen(omitted)};
    return r;
}

static const char *serialized(const char *url)
{
    static char out[WAY_ORIGIN_TEXT_MAX];
    way_origin_t o;
    way_origin_of(url, 0, &o);
    if (!way_origin_serialize(&o, out, sizeof(out)))
        strcpy(out, "<did not fit>");
    return out;
}

static bool same(const char *a, const char *b)
{
    way_origin_t x, y;
    way_origin_of(a, 0, &x);
    way_origin_of(b, 0, &y);
    return way_origin_same(&x, &y);
}

static bool same_site(const char *a, const char *b)
{
    way_origin_t x, y;
    way_origin_of(a, 0, &x);
    way_origin_of(b, 0, &y);
    return way_origin_same_site(&x, &y);
}

static bool safelisted(const char *name, const char *value)
{
    return way_header_cors_safelisted(name, strlen(name), value, strlen(value));
}

static bool forbidden(const char *name, const char *value)
{
    return way_header_forbidden_request(name, strlen(name), value, strlen(value));
}

static const char *unsafe_names(const char *block)
{
    static char out[512];
    if (way_cors_unsafe_names(block, strlen(block), out, sizeof(out)) < 0)
        strcpy(out, "<did not fit>");
    return out;
}

static way_hop_t hop(Req *q, const char *url, way_refusal_t *why)
{
    return way_main_fetch(&q->r, url, why);
}

// ── Origins (HTML § origin, Fetch § 3.2's serialization) ───────────────

static void origins(void)
{
    expect_text("1 tuple, lowercased, default port dropped", serialized("http://Example.COM/x"), "http://example.com");
    way_origin_t o;
    way_origin_of("http://Example.COM/x", 0, &o);
    expect("1 effective port", !o.opaque && o.port == 80 && strcmp(o.host, "example.com") == 0, NULL);
    expect_text("2 https default port", serialized("https://a.test:443/"), "https://a.test");
    expect_text("3 explicit port kept", serialized("https://a.test:8443/"), "https://a.test:8443");
    expect("4 :80 and none are one origin", same("http://a.test:80", "http://a.test/"), NULL);
    expect("5 scheme differs", !same("http://a.test", "https://a.test"), NULL);
    expect("6 port differs", !same("http://a.test", "http://a.test:8080"), NULL);
    expect("7 host differs", !same("http://a.test", "http://b.a.test"), NULL);
    expect_text("8 file is opaque", serialized("file:///etc/x"), "null");
    expect_text("9 about:blank opaque", serialized("about:blank"), "null");
    expect_text("9 data: opaque", serialized("data:,x"), "null");
    expect_text("9 javascript: opaque", serialized("javascript:1"), "null");
    expect_text("10 unparseable is opaque", serialized("http://a b/"), "null");
    way_origin_t p, q;
    way_origin_of("file:///x", 0, &p);
    way_origin_of("file:///x", 0, &q);
    expect("11 identity 0 is equal to nothing", !way_origin_same(&p, &q) && !way_origin_same(&p, &p), NULL);
    way_origin_of("file:///x", 9, &p);
    way_origin_of("file:///y", 9, &q);
    expect("11 an opaque origin is itself", way_origin_same(&p, &p) && way_origin_same(&p, &q), NULL);
    way_origin_of("file:///y", 10, &q);
    expect("11 two opaque origins differ", !way_origin_same(&p, &q), NULL);
    expect("11 a file's opaque origin is marked", p.opaque && p.file && q.file, NULL);
    way_origin_of("data:,x", 9, &q);
    expect("11 the mark decides no comparison", !q.file && way_origin_same(&p, &q), NULL);
    char text[WAY_ORIGIN_TEXT_MAX];
    expect("11 nor the serialization", way_origin_serialize(&p, text, sizeof(text)) && strcmp(text, "null") == 0, NULL);
    way_origin_of("about:blank", 0, &q);
    expect("11 no other opaque origin is marked", !q.file, NULL);
    way_origin_of("blob:file:///x", 0, &q);
    expect("11 nor a blob: of a file", q.opaque && !q.file, NULL);
    way_origin_of("http://a.test/", 0, &q);
    expect("11 nor a tuple", !q.opaque && !q.file, NULL);
    // Who may read a file of this machine, by each spelling of its address;
    // what is no file is nobody's here to refuse.
    static const char *const files[] = {"file:///etc/hosts", "FILE:///etc/hosts", "File:/etc/hosts",
                                        "file://localhost/etc/hosts", "file:///../etc/hosts", "file:"};
    static const char *const others[] = {"https://a.test/", "http://a.test/file:///x", "data:text/html,file:///x",
                                         "blob:file:///x", "about:blank", "files:///x", "/etc/hosts", ""};
    for (size_t i = 0; i < FILE_ASKERS; i++) {
        way_origin_of(kFileAskers[i].url, 9, &q);
        for (size_t f = 0; f < sizeof(files) / sizeof(files[0]); f++)
            expect("11c who may read a file", way_file_refused(&q, files[f]) == !kFileAskers[i].may,
                   kFileAskers[i].who);
        for (size_t f = 0; f < sizeof(others) / sizeof(others[0]); f++)
            expect("11c what is no file is not refused", !way_file_refused(&q, others[f]), others[f]);
    }
    expect("11c nobody known asks for no file", way_file_refused(NULL, "file:///x"), NULL);
    memset(&q, 0, sizeof(q));
    expect("11c an origin never filled in reads none", way_file_refused(&q, "file:///x"), NULL);
    expect("11d and is nobody's", !way_origin_named(&q), NULL);
    static const char *const somebody[] = {"https://a.test/p", "http://a.test/p", "file:///x", "data:text/html,x",
                                           "about:blank", "blob:null/1", "", NULL};
    for (size_t i = 0; i < sizeof(somebody) / sizeof(somebody[0]); i++) {
        way_origin_t made;
        way_origin_of(somebody[i], 0, &made);
        expect("11d one made of any address is somebody's", way_origin_named(&made), somebody[i]);
    }
    q.file = true;
    expect("11c the mark alone is not enough", way_file_refused(&q, "file:///x"), NULL);
    expect("11b an address with no tuple origin is an answer",
           way_origin_of("http://a b/", 0, &q) && way_origin_of("data:,x", 0, &q) &&
           way_origin_of("file:///x", 0, &q) && way_origin_of(NULL, 0, &q), NULL);
    fail_at = allocations + 1;
    bool answered = way_origin_of("http://a.test/", 0, &q);
    fail_at = 0;
    expect("11b no memory is the one false answer, and reads as opaque", !answered && q.opaque && !q.file, NULL);
    fail_at = allocations + 1;
    answered = way_origin_of("blob:http://a.test/u", 0, &q);
    fail_at = 0;
    expect("11b and through a blob:'s inner address", !answered && q.opaque, NULL);
    expect_text("12 blob: has its inner origin", serialized("blob:http://a.test/uuid"), "http://a.test");
    expect_text("12 blob: of file is opaque", serialized("blob:file:///x"), "null");
    expect_text("13 ws and ftp are tuples", serialized("WS://h.test:80/"), "ws://h.test");
    expect_text("13 ftp port", serialized("ftp://h.test:2121/"), "ftp://h.test:2121");
    expect_text("13 IP literal", serialized("http://10.0.0.1:8080/x"), "http://10.0.0.1:8080");
    expect("14 same site ignores ports", same_site("http://a.test", "http://a.test:81"), NULL);
    expect("14 same site keeps the scheme", !same_site("http://a.test", "https://a.test"), NULL);
    expect("14 a subdomain is of its parent's site", same_site("http://a.test", "http://b.a.test"), NULL);
    expect("14 sibling subdomains are one site", same_site("http://www.a.test", "http://static.a.test"), NULL);
    expect("14 two names under co.uk are two sites", !same_site("http://example.co.uk", "http://other.co.uk"),
           NULL);
    expect("14 two names under one co.uk name are one site",
           same_site("http://a.example.co.uk", "http://b.example.co.uk"), NULL);
    expect("14 a public suffix is a site alone", !same_site("http://co.uk", "http://example.co.uk"), NULL);
    expect("14 a name inside another's tail is not its site", !same_site("http://a.test", "http://b.a.test.evil"),
           NULL);
    expect("14 two IPv4 literals sharing a tail are two sites", !same_site("http://10.1.2.3", "http://11.1.2.3"),
           NULL);
    char small[8];
    way_origin_of("https://long.example.test", 0, &o);
    expect("serialize refuses a short buffer", !way_origin_serialize(&o, small, sizeof(small)), NULL);
}

// ── Methods and request headers (§ 2.2.1, § 2.2.2) ─────────────────────

static void methods_and_headers(void)
{
    expect("15 GET HEAD POST", way_method_safelisted("GET") && way_method_safelisted("HEAD") &&
                               way_method_safelisted("POST"), NULL);
    char m[WAY_METHOD_MAX] = "get";
    expect("15 get is not, before normalizing", !way_method_safelisted(m), NULL);
    way_method_normalize(m);
    expect_text("15 get normalizes", m, "GET");
    expect("16 PUT DELETE PATCH patch OPTIONS CHICKEN", !way_method_safelisted("PUT") &&
           !way_method_safelisted("DELETE") && !way_method_safelisted("PATCH") &&
           !way_method_safelisted("patch") && !way_method_safelisted("OPTIONS") &&
           !way_method_safelisted("CHICKEN"), NULL);
    const char *normal[][2] = {{"delete", "DELETE"}, {"Get", "GET"}, {"head", "HEAD"}, {"options", "OPTIONS"},
                               {"post", "POST"}, {"pUt", "PUT"}, {"patch", "patch"}, {"Egg", "Egg"}};
    for (size_t i = 0; i < sizeof(normal) / sizeof(normal[0]); i++) {
        snprintf(m, sizeof(m), "%s", normal[i][0]);
        way_method_normalize(m);
        expect_text("17 normalize", m, normal[i][1]);
    }
    expect("18 forbidden methods", way_method_forbidden("CONNECT", 7) && way_method_forbidden("trace", 5) &&
           way_method_forbidden("Track", 5) && !way_method_forbidden("PATCH", 5), NULL);
    expect("method is a token", way_method_ok("PATCH", 5) && !way_method_ok("GE T", 4) && !way_method_ok("", 0), NULL);
    const char *unsafe = "\"():<>?@[\\]{}\x7f\x01";
    for (const char *u = unsafe; *u; u++) {
        char v[16];
        snprintf(v, sizeof(v), "a%cb", *u);
        expect("19 an unsafe byte in Accept", !safelisted("Accept", v), v);
    }
    expect("19 a tab is safe", safelisted("Accept", "a\tb"), NULL);
    expect("20 Accept json", safelisted("Accept", "application/json"), NULL);
    char long_value[200];
    memset(long_value, 'a', 128);
    long_value[128] = '\0';
    expect("20 128 bytes", safelisted("Accept", long_value), NULL);
    long_value[128] = 'a';
    long_value[129] = '\0';
    expect("20 129 bytes", !safelisted("Accept", long_value), NULL);
    expect("21 Accept-Language", safelisted("Accept-Language", "en-US,en;q=0.9"), NULL);
    expect("21 underscore", !safelisted("accept-language", "en_US"), NULL);
    expect("22 Content-Language", safelisted("Content-Language", "de-DE"), NULL);
    expect("22 slash", !safelisted("Content-Language", "de/DE"), NULL);
    expect("23 text/plain", safelisted("Content-Type", "text/plain"), NULL);
    expect("23 urlencoded", safelisted("Content-Type", "application/x-www-form-urlencoded"), NULL);
    expect("23 multipart", safelisted("content-type", "multipart/form-data; boundary=x"), NULL);
    expect("24 case folded essence", safelisted("Content-Type", "TEXT/PLAIN; charset=UTF-8"), NULL);
    expect("25 json", !safelisted("Content-Type", "application/json"), NULL);
    expect("25 an unsafe byte in a parameter", !safelisted("Content-Type", "text/plain; a=\"x\""), NULL);
    expect("26 two types in one value", !safelisted("Content-Type", "text/plain, application/json"), NULL);
    expect("27 no subtype", !safelisted("Content-Type", "text"), NULL);
    expect("27 empty subtype", !safelisted("Content-Type", "text/"), NULL);
    expect("28 bytes=0-", safelisted("Range", "bytes=0-"), NULL);
    expect("28 bytes=5-10", safelisted("range", "bytes=5-10"), NULL);
    expect("28 bytes=-500", !safelisted("Range", "bytes=-500"), NULL);
    expect("28 two ranges", !safelisted("Range", "bytes=0-1,5-6"), NULL);
    expect("28 white space", !safelisted("Range", "bytes = 0-"), NULL);
    expect("28 start past end", !safelisted("Range", "bytes=10-5"), NULL);
    expect("28 long numbers compared as numbers", safelisted("Range", "bytes=0009-10") &&
           !safelisted("Range", "bytes=100000000000000000000-99999999999999999999"), NULL);
    expect("28 Bytes is not bytes", !safelisted("Range", "Bytes=0-"), NULL);
    expect("29 others", !safelisted("X-Requested-With", "x") && !safelisted("Authorization", "x") &&
           !safelisted("Cache-Control", "no-cache"), NULL);
    expect_text("30 sorted lowercase set", unsafe_names("X-B: 1\r\nx-a: 2\r\nX-A: 3\r\nAccept: */*\r\n"), "x-a,x-b");
    expect_text("31 judged per entry",
                unsafe_names("Content-Type: application/json\r\nContent-Type: text/plain\r\n"), "content-type");
    char block[4096];
    // Eight safelisted Accept-Language values of 128 bytes: 1024, then 1025.
    size_t used = 0;
    for (int i = 0; i < 8; i++) {
        used += (size_t)snprintf(block + used, sizeof(block) - used, "Accept-Language: ");
        memset(block + used, 'a', 128);
        used += 128;
        used += (size_t)snprintf(block + used, sizeof(block) - used, "\r\n");
    }
    expect_text("32 1024 bytes of safelisted values", unsafe_names(block), "");
    snprintf(block + used, sizeof(block) - used, "Accept: a\r\n");
    expect_text("32 1025 bytes make them all unsafe", unsafe_names(block), "accept,accept-language");
    char tiny[4];
    expect("unsafe names refuse a short buffer",
           way_cors_unsafe_names("X-Long-Name: 1\r\n", 16, tiny, sizeof(tiny)) == -1, NULL);
    expect("unsafe names count with no buffer", way_cors_unsafe_names("X-A: 1\r\nX-B: 2\r\n", 16, NULL, 0) == 2, NULL);
    expect("33 Authorization", way_header_non_wildcard("Authorization", 13) &&
           way_header_non_wildcard("authorization", 13) && !way_header_non_wildcard("X-Auth", 6), NULL);
    expect("34 no-cors safelisted", way_header_no_cors_safelisted("Accept", 6, "*/*", 3) &&
           !way_header_no_cors_safelisted("Content-Type", 12, "application/json", 16) &&
           !way_header_no_cors_safelisted("X-Foo", 5, "1", 1) &&
           !way_header_no_cors_safelisted("Range", 5, "bytes=0-", 8) &&
           way_header_privileged_no_cors("Range", 5), NULL);
    const char *names[] = {"Accept-Charset", "Accept-Encoding", "Access-Control-Request-Headers",
                           "Access-Control-Request-Method", "Connection", "Content-Length", "Cookie",
                           "Cookie2", "Date", "DNT", "Expect", "Host", "Keep-Alive", "Origin", "Referer",
                           "Set-Cookie", "TE", "Trailer", "Transfer-Encoding", "Upgrade", "Via"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        char up[64];
        snprintf(up, sizeof(up), "%s", names[i]);
        for (char *c = up; *c; c++)
            *c = (char)((*c >= 'a' && *c <= 'z') ? *c - 32 : *c);
        expect("35 forbidden name", forbidden(names[i], "x") && forbidden(up, "x"), names[i]);
    }
    expect("35 proxy- and sec-", forbidden("Proxy-Foo", "x") && forbidden("sec-foo", "x"), NULL);
    expect("35 not prefixes alone", !forbidden("Proxy", "x") && !forbidden("Sector", "x"), NULL);
    expect("36 override GET", !forbidden("X-HTTP-Method-Override", "GET"), NULL);
    expect("36 override GET, TRACE", forbidden("X-HTTP-Method-Override", "GET, TRACE"), NULL);
    expect("36 X-HTTP-Method connect", forbidden("x-http-method", "connect"), NULL);
    expect("36 a quoted method is its quotes too", !forbidden("X-Method-Override", "\"CONNECT\""), NULL);
    expect("36 a comma inside quotes", !forbidden("X-Method-Override", "\"a,TRACE\""), NULL);
    expect("37 User-Agent (stated divergence)", forbidden("User-Agent", "x"), NULL);
    expect("38 forbidden response names", way_header_forbidden_response("Set-Cookie", 10) &&
           way_header_forbidden_response("set-cookie2", 11) && !way_header_forbidden_response("Set-Cookie3", 11), NULL);
    expect("request-body names", way_header_request_body("Content-Type", 12) &&
           way_header_request_body("content-encoding", 16) && way_header_request_body("Content-Location", 16) &&
           way_header_request_body("Content-Language", 16) && !way_header_request_body("Content-Length", 14), NULL);
    expect("names are tokens", way_header_name_ok("X-Foo", 5) && !way_header_name_ok("X Foo", 5) &&
           !way_header_name_ok("", 0) && !way_header_name_ok("X:", 2), NULL);
    expect("values", way_header_value_ok("a b", 3) && way_header_value_ok("", 0) &&
           !way_header_value_ok(" a", 2) && !way_header_value_ok("a\t", 2) && !way_header_value_ok("a\rb", 3) &&
           !way_header_value_ok("a\nb", 3), NULL);
    const char *v = " \t\r\nx y\n ";
    size_t vl = strlen(v);
    way_header_value_normalize(&v, &vl);
    expect("normalize takes HTTP white space off both ends", vl == 3 && memcmp(v, "x y", 3) == 0, NULL);
    size_t at = 0;
    way_header_t h;
    const char *bad[] = {"X-Foo:1\r\n", "X-Foo: 1\n", "X-Foo: 1", ": 1\r\n", "X-Foo: 1\r"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        at = 0;
        expect("a malformed block line stops the walk", !way_header_next(bad[i], strlen(bad[i]), &at, &h), bad[i]);
    }
    at = 0;
    expect("an empty value", way_header_next("A: \r\n", 5, &at, &h) && h.value_len == 0 && at == 5, NULL);
}

static void mime(void)
{
    char e[WAY_MIME_ESSENCE_MAX], c[WAY_MIME_CHARSET_MAX];
    expect("mime: type and charset", way_mime_parse(" Text/HTML ; Charset=\"UTF-8\" ", 30, e, sizeof(e), c, sizeof(c)) &&
           strcmp(e, "text/html") == 0 && strcmp(c, "UTF-8") == 0, e);
    expect("mime: the first charset wins", way_mime_parse("a/b;charset=x;charset=y", 23, e, sizeof(e), c, sizeof(c)) &&
           strcmp(c, "x") == 0, c);
    const char *twice = "a/b;charset=\"\x01\";charset=y";
    expect("mime: an invalid charset is skipped", way_mime_parse(twice, strlen(twice), e, sizeof(e), c, sizeof(c)) &&
           strcmp(c, "y") == 0, c);
    expect("mime: no slash", !way_mime_parse("text", 4, e, sizeof(e), c, sizeof(c)), NULL);
    expect("mime: not a token", !way_mime_parse("te xt/plain", 11, e, sizeof(e), NULL, 0), NULL);
    expect("mime: an escape in a quoted value", way_mime_parse("a/b;charset=\"u\\tf\"", 18, e, sizeof(e), c, sizeof(c)) &&
           strcmp(c, "utf") == 0, c);
    char tiny[4];
    expect("mime: an essence too long for the buffer", !way_mime_parse("text/plain", 10, tiny, sizeof(tiny), NULL, 0), NULL);
    // Fetch's "extract a MIME type" over a combined value: the standard's
    // own table, and a comma inside a quoted value kept as the value's.
    static const struct { const char *in, *essence, *charset; } kExtract[] = {
        {"text/plain;charset=gbk, text/html", "text/html", ""},
        {"text/html;charset=gbk;a=b, text/html;x=y", "text/html", "gbk"},
        {"text/html;charset=gbk, x/x, text/html;x=y", "text/html", ""},
        {"text/html, */*", "text/html", ""},
        {"text/html, ", "text/html", ""},
        {"text/plain;charset=windows-1252;note=\"a,b\"", "text/plain", "windows-1252"},
        {"text/plain;note=\"a, x/y\"", "text/plain", ""},
    };
    for (size_t i = 0; i < sizeof(kExtract) / sizeof(kExtract[0]); i++) {
        bool ok = way_mime_extract(kExtract[i].in, strlen(kExtract[i].in), e, sizeof(e), c, sizeof(c));
        expect("mime: extracted as Fetch's table says",
               ok && strcmp(e, kExtract[i].essence) == 0 && strcmp(c, kExtract[i].charset) == 0, kExtract[i].in);
    }
    expect("mime: nothing to extract", !way_mime_extract("bogus, */*", 10, e, sizeof(e), c, sizeof(c)), NULL);
    // The same over a response's lines, its Content-Type ones joined, in any
    // case, and no other line read.
    static const struct { const char *in, *essence, *charset; } kLines[] = {
        {"Content-Type: text/css;charset=gbk\r\n", "text/css", "gbk"},
        {"ETag: \"a\"\r\ncontent-TYPE: text/html;charset=gbk\r\nX: text/x\r\nContent-Type: text/html;x=y\r\n", "text/html",
         "gbk"},
        {"Content-Type: text/css\r\nContent-Type: text/plain;charset=utf-8\r\n", "text/plain", "utf-8"},
        {"Content-Types: text/css\r\nX-Content-Type: text/css\r\n", "", ""},
        {"Content-Type: bogus\r\n", "", ""},
        {"Content-Type:\r\n", "", ""},
        {"", "", ""},
    };
    for (size_t i = 0; i < sizeof(kLines) / sizeof(kLines[0]); i++) {
        strcpy(e, "left");
        strcpy(c, "left");
        expect("mime: read from a header block",
               way_mime_of_headers(kLines[i].in, strlen(kLines[i].in), e, sizeof(e), c, sizeof(c)) &&
                   strcmp(e, kLines[i].essence) == 0 && strcmp(c, kLines[i].charset) == 0, kLines[i].in);
    }
    // The same, serialized whole: the chosen part's parameters kept, a
    // carried charset added (quoted when it is not a token).
    static const struct { const char *in, *out; } kExtracted[] = {
        {"text/plain;a=b, bogus", "text/plain;a=b"},
        {"text/html;charset=gbk;a=b, text/html;x=y", "text/html;x=y;charset=gbk"},
        {"multipart/form-data; boundary=q, bogus", "multipart/form-data;boundary=q"},
        {"text/html;charset=\"a b\", text/html", "text/html;charset=\"a b\""},
    };
    for (size_t i = 0; i < sizeof(kExtracted) / sizeof(kExtracted[0]); i++) {
        char got[WAY_MIME_SERIALIZED_MAX];
        bool ok = way_mime_extract_serialized(kExtracted[i].in, strlen(kExtracted[i].in), got, sizeof(got));
        expect("mime: extracted and serialized", ok && strcmp(got, kExtracted[i].out) == 0, ok ? got : kExtracted[i].in);
    }
    // Serialized (MIME Sniffing § 4.6): every parameter that parses, the
    // first of each name, lowercased, a value quoted unless it is a token.
    static const struct { const char *in, *out; } kSerial[] = {
        {"text/plain;foo=bar", "text/plain;foo=bar"},
        {" Text/Plain ; Foo=\"b a\" ; CHARSET=UTF-8;foo=x", "text/plain;foo=\"b a\";charset=UTF-8"},
        {"a/b;x=\"q\\\"\\\\\";y=\"\";z", "a/b;x=\"q\\\"\\\\\";y=\"\""},
        {"a/b;bad name=1;ok=1;=2;n=\"\x01\"", "a/b;ok=1"},
        {"a/b;x=\"a;b\"", "a/b;x=\"a;b\""},
    };
    for (size_t i = 0; i < sizeof(kSerial) / sizeof(kSerial[0]); i++) {
        char out[WAY_MIME_SERIALIZED_MAX];
        bool ok = way_mime_serialize(kSerial[i].in, strlen(kSerial[i].in), out, sizeof(out));
        expect("mime: serialized whole", ok && strcmp(out, kSerial[i].out) == 0, ok ? out : kSerial[i].in);
    }
    char out[WAY_MIME_SERIALIZED_MAX];
    expect("mime: not a MIME type serializes to nothing", !way_mime_serialize("text", 4, out, sizeof(out)), NULL);
    const char *quoted = "text/plain;note=\"a;charset=x\";Charset=latin1;charset=y";
    expect("mime: the charset parameter, not a quoted value's text, is replaced",
           way_mime_serialize_charset(quoted, strlen(quoted), "UTF-8", out, sizeof(out)) &&
           strcmp(out, "text/plain;note=\"a;charset=x\";charset=UTF-8") == 0, out);
    expect("mime: a type with no charset keeps none",
           way_mime_serialize_charset("a/b;x=1", 7, "UTF-8", out, sizeof(out)) && strcmp(out, "a/b;x=1") == 0, out);
    expect("mime: too small an output is refused", !way_mime_serialize("text/plain;a=b", 14, tiny, sizeof(tiny)), NULL);
}

static void response_names(void)
{
    // 39: the CORS-safelisted response-header names, through the filter.
    Req q;
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    way_refusal_t why;
    hop(&q, "http://b.test/", &why);
    char out[1024];
    way_response_t r = resp(200, "Cache-Control: a\r\nContent-Language: b\r\nContent-Length: 1\r\n"
                                 "Content-Type: c\r\nExpires: d\r\nLast-Modified: e\r\nPragma: f\r\nX-Foo: g\r\n");
    way_response_headers(&q.r, WAY_TYPE_CORS, &r, out, sizeof(out));
    expect_text("39 the seven, not X-Foo", out, "Cache-Control: a\r\nContent-Language: b\r\nContent-Length: 1\r\n"
                                               "Content-Type: c\r\nExpires: d\r\nLast-Modified: e\r\nPragma: f\r\n");
}

// ── Main fetch (§ 4.1, § 2.9) ───────────────────────────────────────────

static void main_fetch(void)
{
    Req q;
    way_refusal_t why;
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "X-Foo: 1\r\n", "http://a.test/x");
    expect("40 same origin is basic", hop(&q, "http://a.test/x", &why) == WAY_HOP_BASIC &&
           !way_preflight_capable(&q.r), NULL);
    q.r.tainting = WAY_TAINT_CORS;
    expect("41 never back to basic", hop(&q, "http://a.test/x", &why) == WAY_HOP_CORS, NULL);
    req(&q, "http://a.test/", WAY_MODE_SAME_ORIGIN, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "data:,x");
    expect("42 data: is basic, any mode", hop(&q, "data:,x", &why) == WAY_HOP_DATA && q.r.tainting == WAY_TAINT_BASIC, NULL);
    req(&q, "http://a.test/", WAY_MODE_SAME_ORIGIN, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    expect("43 same-origin mode refuses", hop(&q, "http://b.test/", &why) == WAY_HOP_REFUSED &&
           why == WAY_REFUSE_SAME_ORIGIN, NULL);
    req(&q, "http://a.test/", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    expect("44 no-cors is opaque", hop(&q, "http://b.test/", &why) == WAY_HOP_OPAQUE && q.r.tainting == WAY_TAINT_OPAQUE, NULL);
    for (int i = 0; i < 2; i++) {
        req(&q, "http://a.test/", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
        q.r.redirect = i == 0 ? WAY_REDIRECT_MANUAL : WAY_REDIRECT_ERROR;
        expect("45 no-cors with manual or error", hop(&q, "http://b.test/", &why) == WAY_HOP_REFUSED &&
               why == WAY_REFUSE_NO_CORS, NULL);
    }
    const char *schemes[] = {"file:///x", "about:blank", "blob:http://a.test/u", "ftp://b.test/"};
    for (size_t i = 0; i < sizeof(schemes) / sizeof(schemes[0]); i++) {
        req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", schemes[i]);
        expect("46 other schemes refuse", hop(&q, schemes[i], &why) == WAY_HOP_REFUSED && why == WAY_REFUSE_SCHEME, schemes[i]);
    }
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    expect("47 a simple GET", hop(&q, "http://b.test/", &why) == WAY_HOP_CORS && !way_preflight_capable(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "", "http://b.test/");
    hop(&q, "http://b.test/", &why);
    expect("48 PUT preflights", way_preflight_capable(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "X-Foo: 1\r\n", "http://b.test/");
    hop(&q, "http://b.test/", &why);
    expect("49 X-Foo preflights", way_preflight_capable(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "Accept: text/html\r\n", "http://b.test/");
    hop(&q, "http://b.test/", &why);
    expect("49 Accept does not", !way_preflight_capable(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "Content-Type: application/json\r\n", "http://b.test/");
    hop(&q, "http://b.test/", &why);
    expect("50 a JSON POST preflights", way_preflight_capable(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "Content-Type: text/plain\r\n", "http://b.test/");
    hop(&q, "http://b.test/", &why);
    expect("50 a text POST does not", !way_preflight_capable(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    q.r.preflight_flag = true;
    hop(&q, "http://b.test/", &why);
    expect("51 the flag preflights", way_preflight_capable(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://a.test/");
    q.r.preflight_flag = true;
    hop(&q, "http://a.test/", &why);
    expect("51 not same-origin", !way_preflight_capable(&q.r), NULL);
    const uint16_t bad[] = {0, 1, 22, 25, 6000, 10080, 6667};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char url[64];
        snprintf(url, sizeof(url), "http://b.test:%u/", bad[i]);
        req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", url);
        way_hop_t got = hop(&q, url, &why);
        // Port 0 does not parse: it is refused as an unreadable address.
        expect("52 a bad port", got == WAY_HOP_REFUSED && (why == WAY_REFUSE_PORT || (bad[i] == 0 && why == WAY_REFUSE_URL)), url);
    }
    expect("52 good ports", !way_port_bad("http://b.test:8080/") && !way_port_bad("https://b.test/") &&
           !way_port_bad("http://b.test/") && way_port_bad("https://b.test:25/") && !way_port_bad("data:,x") &&
           way_port_bad("http://b.test:99999/"), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://user@b.test/");
    expect("an address os64 cannot read", hop(&q, "http://user@b.test/", &why) == WAY_HOP_REFUSED &&
           why == WAY_REFUSE_URL, NULL);
    // 53: a same-origin PUT redirected cross-origin preflights on hop 2.
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "", "http://a.test/x");
    hop(&q, "http://a.test/x", &why);
    bool drop;
    way_redirect_follow(&q.r, 307, "http://a.test/x", "http://b.test/y", &drop);
    expect("53 hop 2 preflights", hop(&q, "http://b.test/y", &why) == WAY_HOP_CORS && way_preflight_capable(&q.r), NULL);
    // 54: a cross-origin PUT turned into a GET by a 303 needs none.
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "Content-Type: application/json\r\n", "http://b.test/x");
    q.r.body = true;
    hop(&q, "http://b.test/x", &why);
    way_redirect_follow(&q.r, 303, "http://b.test/x", "http://b.test/y", &drop);
    hop(&q, "http://b.test/y", &why);
    expect("54 after 303, none", strcmp(q.r.method, "GET") == 0 && drop && !way_preflight_capable(&q.r), NULL);
    expect("refusal names", strcmp(way_refusal_name(WAY_REFUSE_MIXED), "mixed content") == 0, NULL);
}

// ── The preflight (§ 4.8) ───────────────────────────────────────────────

static Req cors_request(const char *method, const char *headers, way_credentials_t cred)
{
    Req q;
    way_refusal_t why;
    req(&q, "https://a.test/", WAY_MODE_CORS, cred, method, headers, "https://b.test/r");
    hop(&q, "https://b.test/r", &why);
    q.r.headers = q.headers;            // the copy returned moves the buffer
    return q;
}

static bool judge(Req *q, int32_t status, const char *headers)
{
    q->r.headers = q->headers;
    way_response_t r = resp(status, headers);
    uint32_t age;
    return way_preflight_judge(&q->r, &r, &age);
}

static void preflight(void)
{
    Req q = cors_request("PUT", "", WAY_CREDENTIALS_SAME_ORIGIN);
    char lines[512];
    expect("55 method line", way_preflight_lines(&q.r, lines, sizeof(lines)) &&
           strcmp(lines, "Access-Control-Request-Method: PUT\r\n") == 0, lines);
    q = cors_request("PUT", "X-B: 1\r\nx-a: 2\r\nAccept: */*\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    q.r.headers = q.headers;
    expect("56 headers line", way_preflight_lines(&q.r, lines, sizeof(lines)) &&
           strcmp(lines, "Access-Control-Request-Method: PUT\r\nAccess-Control-Request-Headers: x-a,x-b\r\n") == 0, lines);
    char tiny[40];
    expect("preflight lines refuse a short buffer", !way_preflight_lines(&q.r, tiny, sizeof(tiny)), NULL);
    q = cors_request("PUT", "Accept: */*\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    q.r.headers = q.headers;
    expect("57 no headers line", way_preflight_lines(&q.r, lines, sizeof(lines)) &&
           strstr(lines, "Request-Headers") == NULL, lines);
    // 58: the preflight's Origin; its credentials are the job's (§ 4.6 says
    // never), proved in the scripted-page host.
    char origin[WAY_ORIGIN_TEXT_MAX];
    expect("58 Origin", way_origin_header(&q.r, "https://b.test/r", origin, sizeof(origin)) &&
           strcmp(origin, "https://a.test") == 0, origin);
    q = cors_request("PUT", "", WAY_CREDENTIALS_SAME_ORIGIN);
    const char *good = "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n";
    expect("59 200", judge(&q, 200, good), NULL);
    expect("59 204", judge(&q, 204, good), NULL);
    expect("59 299", judge(&q, 299, good), NULL);
    expect("60 300 301 404 500", !judge(&q, 300, good) && !judge(&q, 301, good) && !judge(&q, 404, good) &&
           !judge(&q, 500, good), NULL);
    expect("61 no ACAO", !judge(&q, 200, "Access-Control-Allow-Methods: PUT\r\n"), NULL);
    const char *star = "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: PUT\r\n";
    expect("61 * without credentials", judge(&q, 200, star), NULL);
    Req qi = cors_request("PUT", "", WAY_CREDENTIALS_INCLUDE);
    expect("61 * with include", !judge(&qi, 200, "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Credentials: true\r\n"
                                                 "Access-Control-Allow-Methods: PUT\r\n"), NULL);
    expect("62 include needs ACAC", !judge(&qi, 200, good), NULL);
    expect("62 True is not true", !judge(&qi, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                   "Access-Control-Allow-Credentials: True\r\nAccess-Control-Allow-Methods: PUT\r\n"), NULL);
    expect("62 true", judge(&qi, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                      "Access-Control-Allow-Credentials: true\r\nAccess-Control-Allow-Methods: PUT\r\n"), NULL);
    expect("63 no ACAM, PUT", !judge(&q, 200, "Access-Control-Allow-Origin: https://a.test\r\n"), NULL);
    Req qp = cors_request("POST", "X-Foo: 1\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("63 no ACAM, POST passes the method", judge(&qp, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                                 "Access-Control-Allow-Headers: x-foo\r\n"), NULL);
    expect("64 methods are case-sensitive", !judge(&q, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                            "Access-Control-Allow-Methods: put\r\n"), NULL);
    Req qd = cors_request("DELETE", "", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("65 * methods", judge(&qd, 200, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: *\r\n"), NULL);
    Req qdi = cors_request("DELETE", "", WAY_CREDENTIALS_INCLUDE);
    expect("65 * methods not under include", !judge(&qdi, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                               "Access-Control-Allow-Credentials: true\r\nAccess-Control-Allow-Methods: *\r\n"), NULL);
    expect("66 list with OWS and empties", judge(&q, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                          "Access-Control-Allow-Methods: GET,, PUT ,\r\n"), NULL);
    expect("66 across two lines", judge(&q, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                 "Access-Control-Allow-Methods: GET\r\nAccess-Control-Allow-Methods: PUT\r\n"), NULL);
    expect("67 not a token", !judge(&q, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                             "Access-Control-Allow-Methods: PU T\r\n"), NULL);
    Req qf = cors_request("GET", "", WAY_CREDENTIALS_SAME_ORIGIN);
    qf.r.preflight_flag = true;
    expect("68 flag with no ACAM", judge(&qf, 200, "Access-Control-Allow-Origin: https://a.test\r\n"), NULL);
    Req qh = cors_request("GET", "X-Foo: 1\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("69 named", judge(&qh, 200, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Headers: x-foo\r\n"), NULL);
    expect("69 absent", !judge(&qh, 200, "Access-Control-Allow-Origin: https://a.test\r\n"), NULL);
    expect("70 *", judge(&qh, 200, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Headers: *\r\n"), NULL);
    Req qhi = cors_request("GET", "X-Foo: 1\r\n", WAY_CREDENTIALS_INCLUDE);
    expect("70 * under include", !judge(&qhi, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                   "Access-Control-Allow-Credentials: true\r\nAccess-Control-Allow-Headers: *\r\n"), NULL);
    Req qa = cors_request("GET", "Authorization: x\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("71 * is not Authorization", !judge(&qa, 200, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Headers: *\r\n"), NULL);
    expect("71 named beside *", judge(&qa, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                "Access-Control-Allow-Headers: *, authorization\r\n"), NULL);
    expect("71 case-insensitive", judge(&qa, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                  "Access-Control-Allow-Headers: AUTHORIZATION\r\n"), NULL);
    Req qb = cors_request("GET", "X-Foo: 1\r\nX-Baz: 2\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("72 one unnamed", !judge(&qb, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                              "Access-Control-Allow-Headers: x-foo, x-bar\r\n"), NULL);
    expect("73 not a field-name", !judge(&qh, 200, "Access-Control-Allow-Origin: https://a.test\r\n"
                                                   "Access-Control-Allow-Headers: x foo\r\n"), NULL);
    const char *ok = "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n";
    q.r.headers = q.headers;
    way_response_t r = resp_omitting(200, ok, "access-control-allow-origin\r\n");
    uint32_t age;
    expect("75 ACAO unreadable", !way_preflight_judge(&q.r, &r, &age), NULL);
    r = resp_omitting(200, ok, "Access-Control-Allow-Methods\r\n");
    expect("75 ACAM unreadable", !way_preflight_judge(&q.r, &r, &age), NULL);
    qh.r.headers = qh.headers;
    r = resp_omitting(200, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Headers: x-foo\r\n",
                      "access-control-allow-headers\r\n");
    expect("75 ACAH unreadable", !way_preflight_judge(&qh.r, &r, &age), NULL);
}

// ── The preflight cache (§ 4.9) ─────────────────────────────────────────

static bool needed(way_preflight_t *c, Req *q, const char *url, uint64_t now)
{
    q->r.headers = q->headers;
    return way_preflight_needed(c, &q->r, url, now);
}

static void store(way_preflight_t *c, Req *q, const char *url, const char *headers, uint64_t now)
{
    q->r.headers = q->headers;
    way_response_t r = resp(200, headers);
    uint32_t age;
    if (way_preflight_judge(&q->r, &r, &age))
        way_preflight_store(c, &q->r, url, &r, age, now);
}

static void cache(void)
{
    const char *url = "https://b.test/r";
    way_preflight_t *c = way_preflight_new();
    Req q = cors_request("PUT", "", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("a NULL cache always wants one", way_preflight_needed(NULL, &q.r, url, 0), NULL);
    store(c, &q, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n", 1000);
    expect("76 5 s by default: hit at 4.999", !needed(c, &q, url, 5999), NULL);
    expect("76 miss at 5", needed(c, &q, url, 6000), NULL);
    expect("76 expired entries go", way_preflight_count(c) == 0, NULL);
    store(c, &q, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                      "Access-Control-Max-Age: 600\r\n", 0);
    expect("77 600 s", !needed(c, &q, url, 599999) && needed(c, &q, url, 600000), NULL);
    store(c, &q, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                      "Access-Control-Max-Age: 100000\r\n", 0);
    expect("78 capped at 7200 s", !needed(c, &q, url, 7199999) && needed(c, &q, url, 7200000), NULL);
    store(c, &q, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                      "Access-Control-Max-Age: 0\r\n", 0);
    expect("79 0 keeps nothing", way_preflight_count(c) == 0, NULL);
    const char *ages[] = {"Access-Control-Max-Age: -1\r\n", "Access-Control-Max-Age: 1.5\r\n",
                          "Access-Control-Max-Age: abc\r\n", "Access-Control-Max-Age: 600\r\nAccess-Control-Max-Age: 600\r\n"};
    for (size_t i = 0; i < sizeof(ages) / sizeof(ages[0]); i++) {
        char h[512];
        snprintf(h, sizeof(h), "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n%s", ages[i]);
        store(c, &q, url, h, 1000000);
        expect("80 failure is 5 s", !needed(c, &q, url, 1004999) && needed(c, &q, url, 1005000), ages[i]);
    }
    q.r.headers = q.headers;
    way_response_t r = resp_omitting(200, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                                          "Access-Control-Max-Age: 600\r\n", "access-control-max-age\r\n");
    uint32_t age;
    expect("an unreadable Max-Age keeps nothing", way_preflight_judge(&q.r, &r, &age) && age == 0, NULL);
    // 81: the key.
    store(c, &q, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                      "Access-Control-Max-Age: 600\r\n", 2000000);
    Req other;
    way_refusal_t why;
    req(&other, "https://c.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "", url);
    hop(&other, url, &why);
    expect("81 another origin", needed(c, &other, url, 2000001), NULL);
    expect("81 another URL", needed(c, &q, "https://b.test/s", 2000001), NULL);
    expect("81 another query", needed(c, &q, "https://b.test/r?b", 2000001), NULL);
    expect("81 the same", !needed(c, &q, url, 2000001), NULL);
    Req qi = cors_request("PUT", "", WAY_CREDENTIALS_INCLUDE);
    expect("82 uncredentialed does not answer include", needed(c, &qi, url, 2000001), NULL);
    Req qp = cors_request("PATCH", "", WAY_CREDENTIALS_SAME_ORIGIN);
    Req qpi = cors_request("PATCH", "", WAY_CREDENTIALS_INCLUDE);
    store(c, &qpi, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Credentials: true\r\n"
                        "Access-Control-Allow-Methods: PATCH\r\nAccess-Control-Max-Age: 600\r\n", 2000000);
    expect("82 credentialed answers both", !needed(c, &qp, url, 2000001) && !needed(c, &qpi, url, 2000001), NULL);
    // 83: a redirect-tainted request's key is "null".
    Req qt = cors_request("PUT", "", WAY_CREDENTIALS_SAME_ORIGIN);
    qt.r.rtaint = WAY_RTAINT_CROSS_SITE;
    expect("83 null-origin does not take the untainted one", needed(c, &qt, url, 2000001), NULL);
    store(c, &qt, url, "Access-Control-Allow-Origin: null\r\nAccess-Control-Allow-Methods: DELETE\r\n"
                       "Access-Control-Max-Age: 600\r\n", 2000000);
    Req qdel = cors_request("DELETE", "", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("83 nor the reverse", needed(c, &qdel, url, 2000001), NULL);
    way_preflight_free(c);

    c = way_preflight_new();
    Req qs = cors_request("PUT", "", WAY_CREDENTIALS_INCLUDE);
    store(c, &qs, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Credentials: true\r\n"
                       "Access-Control-Allow-Methods: PUT, *\r\nAccess-Control-Max-Age: 600\r\n", 0);
    Req qx = cors_request("DELETE", "", WAY_CREDENTIALS_INCLUDE);
    Req qy = cors_request("DELETE", "", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("84 a * never answers include (stated tightening)", needed(c, &qx, url, 1), NULL);
    expect("84 a * answers the uncredentialed", !needed(c, &qy, url, 1), NULL);
    Req qh = cors_request("GET", "X-Foo: 1\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    store(c, &qh, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Headers: *\r\n"
                       "Access-Control-Max-Age: 600\r\n", 0);
    Req qa = cors_request("GET", "Authorization: x\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("85 header * answers X-Foo", !needed(c, &qh, url, 1), NULL);
    expect("85 not Authorization", needed(c, &qa, url, 1), NULL);
    Req ql = cors_request("put", "", WAY_CREDENTIALS_SAME_ORIGIN);
    snprintf(ql.r.method, sizeof(ql.r.method), "Put");
    way_preflight_free(c);
    c = way_preflight_new();
    store(c, &q, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                      "Access-Control-Max-Age: 600\r\n", 0);
    expect("86 methods byte-exact", needed(c, &ql, url, 1), NULL);
    Req q2 = cors_request("PUT", "X-A: 1\r\nX-B: 2\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    store(c, &q2, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                       "Access-Control-Allow-Headers: x-a, x-b\r\nAccess-Control-Max-Age: 600\r\n", 0);
    expect("87 all cached", !needed(c, &q2, url, 1), NULL);
    Req q3 = cors_request("PUT", "X-A: 1\r\nX-C: 2\r\n", WAY_CREDENTIALS_SAME_ORIGIN);
    expect("87 one uncached name", needed(c, &q3, url, 1), NULL);
    int32_t before = way_preflight_count(c);
    store(c, &q2, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                       "Access-Control-Allow-Headers: X-A, x-b\r\nAccess-Control-Max-Age: 900\r\n", 0);
    expect("88 updated, not duplicated", way_preflight_count(c) == before && !needed(c, &q2, url, 899000), NULL);
    q2.r.headers = q2.headers;
    way_preflight_clear(c, &q2.r, url);
    expect("74 clear", way_preflight_count(c) == 0, NULL);
    // 89: the cap.
    for (int i = 0; i < WAY_PREFLIGHT_ENTRIES_MAX; i++) {
        char u[64];
        snprintf(u, sizeof(u), "https://b.test/%d", i);
        char h[256];
        snprintf(h, sizeof(h), "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                               "Access-Control-Max-Age: %d\r\n", i == 5 ? 10 : 1000);
        store(c, &q, u, h, 0);
    }
    expect("89 full", way_preflight_count(c) == WAY_PREFLIGHT_ENTRIES_MAX, NULL);
    store(c, &q, "https://b.test/new", "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                                       "Access-Control-Max-Age: 1000\r\n", 1);
    expect("89 the soonest went", way_preflight_count(c) == WAY_PREFLIGHT_ENTRIES_MAX &&
           needed(c, &q, "https://b.test/5", 2) && !needed(c, &q, "https://b.test/new", 2) &&
           !needed(c, &q, "https://b.test/6", 2), NULL);
    store(c, &q, "https://b.test/newer", "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                                         "Access-Control-Max-Age: 1000\r\n", 20000);
    expect("89 expired first", way_preflight_count(c) <= WAY_PREFLIGHT_ENTRIES_MAX &&
           !needed(c, &q, "https://b.test/newer", 20001), NULL);
    way_preflight_free(c);
    // 90: partitions.
    c = way_preflight_new();
    Req pa, pb;
    req(&pa, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "", url);
    hop(&pa, url, &why);
    req(&pb, "https://a.test:8443/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "", url);
    hop(&pb, url, &why);
    store(c, &pa, url, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                       "Access-Control-Max-Age: 600\r\n", 0);
    expect("90 the other origin of one site misses on origin", needed(c, &pb, url, 1), NULL);
    // The partition is the page's site: its scheme and registrable domain.
    static const struct { const char *page, *want; } sites[] = {
        {"https://www.a.test/p", "https a.test"},
        {"https://static.a.test:8443/", "https a.test"},
        {"http://www.a.test/", "http a.test"},
        {"https://a.example.co.uk/", "https example.co.uk"},
        {"https://co.uk/", "https co.uk"},
        {"https://10.1.2.3/", "https 10.1.2.3"},
        {"http://intranet/", "http intranet"},
    };
    for (size_t i = 0; i < sizeof(sites) / sizeof(sites[0]); i++) {
        way_origin_t page;
        way_origin_of(sites[i].page, 0, &page);
        char part[WAY_PARTITION_MAX], name[96];
        way_partition_of(&page, part, sizeof(part));
        snprintf(name, sizeof(name), "90 partition of %s", sites[i].page);
        expect_text(name, part, sites[i].want);
    }
    // 91: the clock is the caller's; nothing here reads a wall clock.
    expect("91 an earlier clock is not an expiry", !needed(c, &pa, url, 0), NULL);
    way_preflight_free(c);
}

// ── Redirect-taint (§ 2.2.5) ────────────────────────────────────────────

// The URL list `urls` followed from a page of `page`; `*taint` (unless
// NULL) is the redirect-taint it ends with, and the answer is the
// serialized request origin.
static const char *chain_from(const char *page, const char *const *urls, size_t n, way_rtaint_t *taint)
{
    static char out[WAY_ORIGIN_TEXT_MAX];
    Req q;
    req(&q, page, WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", urls[0]);
    for (size_t i = 1; i < n; i++) {
        bool drop;
        way_redirect_follow(&q.r, 302, urls[i - 1], urls[i], &drop);
    }
    way_request_origin(&q.r, out, sizeof(out));
    if (taint != NULL)
        *taint = q.r.rtaint;
    return out;
}

static const char *chain(const char *const *urls, size_t n)
{
    return chain_from("http://a.test/", urls, n, NULL);
}

static void redirect_taint(void)
{
    const char *a[] = {"http://a.test/"};
    expect_text("92 the page's own", chain(a, 1), "http://a.test");
    const char *b[] = {"http://b.test/"};
    expect_text("93 a plain cross-origin request", chain(b, 1), "http://a.test");
    const char *ab[] = {"http://a.test/", "http://b.test/"};
    expect_text("94 from the page's own origin", chain(ab, 2), "http://a.test");
    const char *bc[] = {"http://b.test/", "http://c.test/"};
    expect_text("95 cross-site", chain(bc, 2), "null");
    const char *ba[] = {"http://b.test/", "http://a.test/"};
    expect_text("96 back through another site", chain(ba, 2), "null");
    const char *bb[] = {"http://b.test/", "http://b.test:81/"};
    expect_text("97 same-site taint", chain(bb, 2), "null");
    const char *bca[] = {"http://b.test/", "http://c.test/", "http://a.test/", "http://a.test/x"};
    expect_text("98 never lowered", chain(bca, 4), "null");

    // Between sibling subdomains of one site the taint is same-site, not
    // cross-site; Fetch serializes any taint but same-origin as `null`.
    way_rtaint_t taint;
    const char *sibs[] = {"https://api.a.test/", "https://cdn.a.test/"};
    expect_text("97 siblings: serialized", chain_from("https://www.a.test/", sibs, 2, &taint), "null");
    expect("97 siblings: same-site taint", taint == WAY_RTAINT_SAME_SITE, NULL);
    const char *back[] = {"https://cdn.a.test/", "https://www.a.test/"};
    chain_from("https://www.a.test/", back, 2, &taint);
    expect("97 back to the page through a sibling: same-site taint", taint == WAY_RTAINT_SAME_SITE, NULL);
    const char *own[] = {"https://www.a.test/", "https://cdn.a.test/"};
    expect_text("94 siblings: from the page's own origin, the origin kept",
                chain_from("https://www.a.test/", own, 2, &taint), "https://www.a.test");
    expect("94 siblings: and the taint same-origin", taint == WAY_RTAINT_SAME_ORIGIN, NULL);
    const char *uk[] = {"https://example.co.uk/", "https://other.co.uk/"};
    chain_from("https://www.a.test/", uk, 2, &taint);
    expect("95 two names under co.uk: cross-site taint", taint == WAY_RTAINT_CROSS_SITE, NULL);
}

// ── Credentials, Set-Cookie and the redirect rewrite (§ 4.5–4.7) ───────

static void credentials(void)
{
    Req q;
    way_refusal_t why;
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_INCLUDE, "GET", "", "http://b.test/");
    hop(&q, "http://b.test/", &why);
    expect("99 include, cors", way_credentials_included(&q.r), NULL);
    q.r.tainting = WAY_TAINT_OPAQUE;
    expect("99 include, opaque", way_credentials_included(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://a.test/");
    hop(&q, "http://a.test/", &why);
    expect("100 same-origin, basic", way_credentials_included(&q.r), NULL);
    q.r.tainting = WAY_TAINT_CORS;
    expect("100 same-origin, cors", !way_credentials_included(&q.r), NULL);
    q.r.tainting = WAY_TAINT_OPAQUE;
    expect("100 same-origin, opaque", !way_credentials_included(&q.r), NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_OMIT, "GET", "", "http://a.test/");
    hop(&q, "http://a.test/", &why);
    expect("101 omit", !way_credentials_included(&q.r), NULL);
    // 102 and 103 are the job's (a preflight's request is never the
    // credentialed one; Set-Cookie follows way_credentials_included per hop):
    // the scripted-page host proves them on the wire.
    bool drop;
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST",
        "Content-Type: text/plain\r\nX-Keep: 1\r\nContent-Language: de\r\nContent-Encoding: gzip\r\n"
        "Content-Location: /x\r\n", "http://a.test/p");
    q.r.body = true;
    way_redirect_follow(&q.r, 301, "http://a.test/p", "http://a.test/q", &drop);
    expect("104 301 POST becomes GET", strcmp(q.r.method, "GET") == 0 && drop && !q.r.body, NULL);
    expect_text("104 the body headers go", q.headers, "X-Keep: 1\r\n");
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "Content-Type: text/plain\r\n", "http://a.test/p");
    q.r.body = true;
    way_redirect_follow(&q.r, 302, "http://a.test/p", "http://a.test/q", &drop);
    expect("104 302 POST becomes GET", strcmp(q.r.method, "GET") == 0 && drop && q.headers[0] == '\0', NULL);
    for (int s = 301; s <= 302; s++) {
        req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "Content-Type: text/plain\r\n", "http://a.test/p");
        q.r.body = true;
        way_redirect_follow(&q.r, s, "http://a.test/p", "http://a.test/q", &drop);
        expect("105 301/302 PUT kept", strcmp(q.r.method, "PUT") == 0 && !drop && q.r.body &&
               strcmp(q.headers, "Content-Type: text/plain\r\n") == 0, NULL);
    }
    const char *m303[] = {"POST", "PUT", "DELETE"};
    for (size_t i = 0; i < 3; i++) {
        req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, m303[i], "", "http://a.test/p");
        q.r.body = true;
        way_redirect_follow(&q.r, 303, "http://a.test/p", "http://a.test/q", &drop);
        expect("106 303 makes GET", strcmp(q.r.method, "GET") == 0 && drop, m303[i]);
    }
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "HEAD", "", "http://a.test/p");
    way_redirect_follow(&q.r, 303, "http://a.test/p", "http://a.test/q", &drop);
    expect("106 303 keeps HEAD", strcmp(q.r.method, "HEAD") == 0, NULL);
    for (int s = 307; s <= 308; s++) {
        req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "Content-Type: text/plain\r\n", "http://a.test/p");
        q.r.body = true;
        way_redirect_follow(&q.r, s, "http://a.test/p", "http://a.test/q", &drop);
        expect("107 307/308 keep all", strcmp(q.r.method, "POST") == 0 && !drop && q.r.body &&
               strcmp(q.headers, "Content-Type: text/plain\r\n") == 0, NULL);
    }
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "Authorization: x\r\nX-A: 1\r\n", "http://a.test/p");
    way_redirect_follow(&q.r, 302, "http://a.test/p", "http://a.test/q", &drop);
    expect_text("108 same origin keeps Authorization", q.headers, "Authorization: x\r\nX-A: 1\r\n");
    way_redirect_follow(&q.r, 302, "http://a.test/q", "http://b.test/q", &drop);
    expect_text("108 another origin strips it", q.headers, "X-A: 1\r\n");
    way_redirect_follow(&q.r, 302, "http://b.test/q", "http://a.test/q", &drop);
    expect_text("109 it stays stripped", q.headers, "X-A: 1\r\n");
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://a.test/0");
    bool all = true;
    for (int i = 1; i <= 20; i++) {
        char from[64], to[64];
        snprintf(from, sizeof(from), "http://a.test/%d", i - 1);
        snprintf(to, sizeof(to), "http://a.test/%d", i);
        all = all && way_redirect_follow(&q.r, 302, from, to, &drop) == WAY_FOLLOW_GO;
    }
    expect("110 twenty redirects", all, NULL);
    expect("110 the 21st", way_redirect_follow(&q.r, 302, "http://a.test/20", "http://a.test/21", &drop) == WAY_FOLLOW_REFUSED, NULL);
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://a.test/");
    expect("111 not http", way_redirect_follow(&q.r, 302, "http://a.test/", "mailto:x", &drop) == WAY_FOLLOW_REFUSED, NULL);
    expect("111 unparseable", way_redirect_follow(&q.r, 302, "http://a.test/", "http://a b/", &drop) == WAY_FOLLOW_REFUSED, NULL);
    expect("111 userinfo", way_redirect_follow(&q.r, 302, "http://a.test/", "http://u:p@b.test/", &drop) == WAY_FOLLOW_REFUSED, NULL);
    expect("111 redirect statuses", way_redirect_status(301) && way_redirect_status(308) && !way_redirect_status(300) &&
           !way_redirect_status(304) && !way_redirect_status(305), NULL);
    expect("112 https to http (stated tightening)", way_redirect_follow(&q.r, 302, "https://a.test/", "http://a.test/", &drop) ==
           WAY_FOLLOW_REFUSED, NULL);
    expect("112 http to https is fine", way_redirect_follow(&q.r, 302, "http://a.test/", "https://a.test/", &drop) ==
           WAY_FOLLOW_GO, NULL);
}

// ── The CORS check (§ 4.10, § 3.3.5's table) ───────────────────────────

static bool check(way_credentials_t cred, const char *headers)
{
    Req q;
    way_refusal_t why;
    req(&q, "https://rabbit.invalid/", WAY_MODE_CORS, cred, "GET", "", "https://other.invalid/");
    hop(&q, "https://other.invalid/", &why);
    way_response_t r = resp(200, headers);
    return way_cors_check(&q.r, &r);
}

static void cors_check(void)
{
    expect("113 absent", !check(WAY_CREDENTIALS_OMIT, ""), NULL);
    Req q;
    way_refusal_t why;
    req(&q, "file:///page", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "https://other.invalid/");
    hop(&q, "https://other.invalid/", &why);
    way_response_t r = resp(200, "Access-Control-Allow-Origin: null\r\n");
    expect("114 null for a null origin", way_cors_check(&q.r, &r), NULL);
    expect("114 null for a tuple origin", !check(WAY_CREDENTIALS_OMIT, "Access-Control-Allow-Origin: null\r\n"), NULL);
    expect("115 omit *", check(WAY_CREDENTIALS_OMIT, "Access-Control-Allow-Origin: *\r\n"), NULL);
    expect("115 omit * true", check(WAY_CREDENTIALS_OMIT, "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Credentials: true\r\n"), NULL);
    expect("116 a trailing slash", !check(WAY_CREDENTIALS_OMIT, "Access-Control-Allow-Origin: https://rabbit.invalid/\r\n"), NULL);
    expect("116 exact", check(WAY_CREDENTIALS_OMIT, "Access-Control-Allow-Origin: https://rabbit.invalid\r\n"), NULL);
    expect("117 include *", !check(WAY_CREDENTIALS_INCLUDE, "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Credentials: true\r\n"), NULL);
    expect("118 include exact true", check(WAY_CREDENTIALS_INCLUDE, "Access-Control-Allow-Origin: https://rabbit.invalid\r\n"
                                                                    "Access-Control-Allow-Credentials: true\r\n"), NULL);
    expect("118 True", !check(WAY_CREDENTIALS_INCLUDE, "Access-Control-Allow-Origin: https://rabbit.invalid\r\n"
                                                       "Access-Control-Allow-Credentials: True\r\n"), NULL);
    expect("118 no ACAC", !check(WAY_CREDENTIALS_INCLUDE, "Access-Control-Allow-Origin: https://rabbit.invalid\r\n"), NULL);
    expect("119 byte compare", !check(WAY_CREDENTIALS_OMIT, "Access-Control-Allow-Origin: HTTPS://rabbit.invalid\r\n"), NULL);
    expect("120 two lines", !check(WAY_CREDENTIALS_OMIT, "Access-Control-Allow-Origin: https://rabbit.invalid\r\n"
                                                         "Access-Control-Allow-Origin: https://rabbit.invalid\r\n"), NULL);
    expect("121 two ACAC", !check(WAY_CREDENTIALS_INCLUDE, "Access-Control-Allow-Origin: https://rabbit.invalid\r\n"
                                                           "Access-Control-Allow-Credentials: true\r\nAccess-Control-Allow-Credentials: true\r\n"), NULL);
    expect("same-origin mode credentials act as omit", check(WAY_CREDENTIALS_SAME_ORIGIN, "Access-Control-Allow-Origin: *\r\n"), NULL);
    // 122: the check runs on a redirect response too; the job applies it to
    // every response of a cors hop, and the scripted-page host proves that.
    req(&q, "https://rabbit.invalid/", WAY_MODE_CORS, WAY_CREDENTIALS_INCLUDE, "GET", "", "https://other.invalid/");
    hop(&q, "https://other.invalid/", &why);
    r = resp_omitting(200, "Access-Control-Allow-Origin: https://rabbit.invalid\r\nAccess-Control-Allow-Credentials: true\r\n",
                      "Access-Control-Allow-Origin\r\n");
    expect("123 unreadable ACAO", !way_cors_check(&q.r, &r), NULL);
    r = resp_omitting(200, "Access-Control-Allow-Origin: https://rabbit.invalid\r\nAccess-Control-Allow-Credentials: true\r\n",
                      "x-other\r\naccess-control-allow-credentials\r\n");
    expect("123 unreadable ACAC", !way_cors_check(&q.r, &r), NULL);
    char longer[400];
    snprintf(longer, sizeof(longer), "Access-Control-Allow-Origin: https://rabbit.invalid%0300d\r\n", 0);
    expect("a value longer than any origin", !check(WAY_CREDENTIALS_OMIT, longer), NULL);
}

// ── Response types and exposed headers (§ 2.2.6, § 4.1) ────────────────

static const char *filtered(way_credentials_t cred, way_type_t type, const char *headers, const char *omitted)
{
    static char out[2048];
    Req q;
    way_refusal_t why;
    req(&q, "http://a.test/", WAY_MODE_CORS, cred, "GET", "", "http://b.test/");
    hop(&q, "http://b.test/", &why);
    way_response_t r = resp_omitting(200, headers, omitted);
    if (way_response_headers(&q.r, type, &r, out, sizeof(out)) == SIZE_MAX)
        strcpy(out, "<did not fit>");
    return out;
}

static void response_types(void)
{
    const char *h = "Set-Cookie: a=1\r\nX-Foo: 1\r\nset-cookie2: b\r\nContent-Type: text/plain\r\nX-Bar: 2\r\n";
    expect_text("124 basic keeps all but Set-Cookie", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_BASIC, h, ""),
                "X-Foo: 1\r\nContent-Type: text/plain\r\nX-Bar: 2\r\n");
    expect_text("125 cors keeps the safelisted", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_CORS, h, ""),
                "Content-Type: text/plain\r\n");
    char with[512];
    snprintf(with, sizeof(with), "%sAccess-Control-Expose-Headers: X-Foo, x-bar\r\n", h);
    expect_text("126 exposed", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_CORS, with, ""),
                "X-Foo: 1\r\nContent-Type: text/plain\r\nX-Bar: 2\r\n");
    snprintf(with, sizeof(with), "%sAccess-Control-Expose-Headers: *\r\n", h);
    expect_text("127 * without include", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_CORS, with, ""),
                "X-Foo: 1\r\nContent-Type: text/plain\r\nX-Bar: 2\r\nAccess-Control-Expose-Headers: *\r\n");
    expect_text("128 * under include", filtered(WAY_CREDENTIALS_INCLUDE, WAY_TYPE_CORS, with, ""),
                "Content-Type: text/plain\r\n");
    expect_text("128 a header named *", filtered(WAY_CREDENTIALS_INCLUDE, WAY_TYPE_CORS,
                "*: star\r\nAccess-Control-Expose-Headers: *\r\n", ""), "*: star\r\n");
    snprintf(with, sizeof(with), "%sAccess-Control-Expose-Headers: Set-Cookie\r\n", h);
    expect_text("129 Set-Cookie stays hidden", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_CORS, with, ""),
                "Content-Type: text/plain\r\n");
    snprintf(with, sizeof(with), "%sAccess-Control-Expose-Headers: X Foo\r\n", h);
    expect_text("130 malformed", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_CORS, with, ""), "Content-Type: text/plain\r\n");
    snprintf(with, sizeof(with), "%sAccess-Control-Expose-Headers: X-Foo\r\n", h);
    expect_text("130 unreadable", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_CORS, with, "access-control-expose-headers\r\n"),
                "Content-Type: text/plain\r\n");
    expect_text("131 opaque", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_OPAQUE, h, ""), "");
    expect_text("132 opaqueredirect", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_OPAQUEREDIRECT, h, ""), "");
    expect_text("133 error", filtered(WAY_CREDENTIALS_SAME_ORIGIN, WAY_TYPE_ERROR, h, ""), "");
    Req q;
    way_refusal_t why;
    req(&q, "http://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    hop(&q, "http://b.test/", &why);
    way_response_t r = resp(200, h);
    char tiny[8];
    expect("the filter refuses a short buffer", way_response_headers(&q.r, WAY_TYPE_BASIC, &r, tiny, sizeof(tiny)) == SIZE_MAX, NULL);
    expect("types", way_response_type(&q.r) == WAY_TYPE_CORS && strcmp(way_type_name(WAY_TYPE_OPAQUEREDIRECT), "opaqueredirect") == 0, NULL);
    // 134/135 are the job's sequencing of these answers; the scripted-page
    // host proves them.
    expect("136 bodies", way_response_has_body(&q.r, WAY_TYPE_CORS, 200) && !way_response_has_body(&q.r, WAY_TYPE_CORS, 204) &&
           !way_response_has_body(&q.r, WAY_TYPE_CORS, 205) && !way_response_has_body(&q.r, WAY_TYPE_CORS, 304) &&
           !way_response_has_body(&q.r, WAY_TYPE_CORS, 101) && !way_response_has_body(&q.r, WAY_TYPE_CORS, 103) &&
           !way_response_has_body(&q.r, WAY_TYPE_OPAQUE, 200) && !way_response_has_body(&q.r, WAY_TYPE_OPAQUEREDIRECT, 200) &&
           !way_response_has_body(&q.r, WAY_TYPE_ERROR, 200), NULL);
    snprintf(q.r.method, sizeof(q.r.method), "HEAD");
    expect("136 HEAD", !way_response_has_body(&q.r, WAY_TYPE_BASIC, 200), NULL);
}

// ── The Origin header (§ 3.2) ───────────────────────────────────────────

static const char *origin_header(const char *page, way_mode_t mode, way_policy_t policy, const char *method,
                                 const char *url)
{
    static char out[WAY_ORIGIN_TEXT_MAX];
    Req q;
    way_refusal_t why;
    req(&q, page, mode, WAY_CREDENTIALS_SAME_ORIGIN, method, "", url);
    q.r.policy = policy;
    hop(&q, url, &why);
    if (!way_origin_header(&q.r, url, out, sizeof(out)))
        strcpy(out, "<none>");
    return out;
}

static void origin_headers(void)
{
    expect_text("138 cors GET", origin_header("https://a.test/", WAY_MODE_CORS, 0, "GET", "https://b.test/"), "https://a.test");
    expect_text("138 opaque page", origin_header("file:///x", WAY_MODE_CORS, 0, "GET", "https://b.test/"), "null");
    const char *bc[] = {"https://b.test/", "https://c.test/"};
    (void)bc;
    Req q;
    way_refusal_t why;
    bool drop;
    req(&q, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "https://b.test/");
    hop(&q, "https://b.test/", &why);
    way_redirect_follow(&q.r, 302, "https://b.test/", "https://c.test/", &drop);
    hop(&q, "https://c.test/", &why);
    char out[WAY_ORIGIN_TEXT_MAX];
    expect("138 redirect-tainted", way_origin_header(&q.r, "https://c.test/", out, sizeof(out)) && strcmp(out, "null") == 0, out);
    expect_text("139 basic GET", origin_header("https://a.test/", WAY_MODE_CORS, 0, "GET", "https://a.test/x"), "<none>");
    expect_text("139 basic HEAD", origin_header("https://a.test/", WAY_MODE_CORS, 0, "HEAD", "https://a.test/x"), "<none>");
    expect_text("140 basic POST", origin_header("https://a.test/", WAY_MODE_CORS, 0, "POST", "https://a.test/x"), "https://a.test");
    expect_text("140 basic PUT", origin_header("https://a.test/", WAY_MODE_CORS, 0, "PUT", "https://a.test/x"), "https://a.test");
    expect_text("140 basic DELETE", origin_header("https://a.test/", WAY_MODE_CORS, 0, "DELETE", "https://a.test/x"), "https://a.test");
    expect_text("141 no-cors POST https", origin_header("https://a.test/", WAY_MODE_NO_CORS, WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN,
                                                        "POST", "https://b.test/"), "https://a.test");
    way_policy_t down[] = {WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE, WAY_POLICY_STRICT_ORIGIN, WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN};
    for (size_t i = 0; i < 3; i++)
        expect_text("141 downgrade to loopback", origin_header("https://a.test/", WAY_MODE_NO_CORS, down[i], "POST",
                                                               "http://127.0.0.1/"), "null");
    expect_text("142 no-referrer", origin_header("https://a.test/", WAY_MODE_NO_CORS, WAY_POLICY_NO_REFERRER, "POST",
                                                 "https://b.test/"), "null");
    expect_text("143 same-origin policy, another origin", origin_header("https://a.test/", WAY_MODE_NO_CORS, WAY_POLICY_SAME_ORIGIN,
                                                                        "POST", "https://b.test/"), "null");
    expect_text("143 same-origin policy, same origin", origin_header("https://a.test/", WAY_MODE_NO_CORS, WAY_POLICY_SAME_ORIGIN,
                                                                     "POST", "https://a.test/x"), "https://a.test");
    expect_text("144 unsafe-url", origin_header("https://a.test/", WAY_MODE_NO_CORS, WAY_POLICY_UNSAFE_URL, "POST",
                                                "http://127.0.0.1/"), "https://a.test");
    expect_text("144 origin", origin_header("https://a.test/", WAY_MODE_NO_CORS, WAY_POLICY_ORIGIN, "POST",
                                            "http://127.0.0.1/"), "https://a.test");
    expect_text("145 cors mode ignores the policy", origin_header("https://a.test/", WAY_MODE_CORS, WAY_POLICY_NO_REFERRER,
                                                                  "POST", "https://a.test/x"), "https://a.test");
    // The agent that names an element's origin to its own host (names_origin):
    // a cors request's alone, and a redirect that tainted it still says null.
    req(&q, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "https://a.test/m");
    q.r.names_origin = true;
    hop(&q, "https://a.test/m", &why);
    expect("a script names its origin to its own host", way_origin_header(&q.r, "https://a.test/m", out, sizeof(out)) &&
           strcmp(out, "https://a.test") == 0, out);
    req(&q, "https://a.test/", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "https://a.test/m");
    q.r.names_origin = true;
    hop(&q, "https://a.test/m", &why);
    expect("no-cors names none", !way_origin_header(&q.r, "https://a.test/m", out, sizeof(out)), NULL);

    // A page's no-cors POST through 307s, by an agent that names the page
    // whatever the policy says (post_names_origin, Chrome 159's rows in the
    // kit's rcc and rs307) and by one that does not: `null` from the first
    // hop off the origin asked, and at every hop after it, by both.
    static const struct {
        const char *name;
        way_policy_t policy;
        const char *hops[3], *named, *standard;
    } posts[] = {
        {"to its own host", 0, {"https://a.test/x"}, "https://a.test", "https://a.test"},
        {"to another", 0, {"https://b.test/x"}, "https://a.test", "https://a.test"},
        {"under no-referrer, its own host", WAY_POLICY_NO_REFERRER, {"https://a.test/x"}, "https://a.test", "null"},
        {"under no-referrer, another", WAY_POLICY_NO_REFERRER, {"https://b.test/x"}, "https://a.test", "null"},
        {"under same-origin, another", WAY_POLICY_SAME_ORIGIN, {"https://b.test/x"}, "https://a.test", "null"},
        {"on the origin asked", 0, {"https://b.test/x", "https://b.test/y"}, "https://a.test", "https://a.test"},
        {"on the origin asked, under no-referrer", WAY_POLICY_NO_REFERRER,
         {"https://a.test/x", "https://a.test/y"}, "https://a.test", "null"},
        {"off its own host", 0, {"https://a.test/x", "https://b.test/y"}, "null", "null"},
        {"off another, to its own", 0, {"https://b.test/x", "https://a.test/y"}, "null", "null"},
        {"away and back", WAY_POLICY_UNSAFE_URL, {"https://a.test/x", "https://b.test/y", "https://a.test/z"},
         "null", "null"},
        {"away, and on where it went", 0, {"https://a.test/x", "https://b.test/y", "https://b.test/z"}, "null", "null"},
    };
    for (size_t i = 0; i < sizeof(posts) / sizeof(posts[0]); i++)
        for (int names = 0; names < 2; names++) {
            req(&q, "https://a.test/", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "", posts[i].hops[0]);
            q.r.policy = posts[i].policy;
            q.r.post_names_origin = names;
            const char *at = posts[i].hops[0];
            hop(&q, at, &why);
            for (int h = 1; h < 3 && posts[i].hops[h] != NULL; h++) {
                if (way_redirect_follow(&q.r, 307, at, posts[i].hops[h], &drop) != WAY_FOLLOW_GO)
                    expect("a no-cors POST follows its 307", false, posts[i].name);
                at = posts[i].hops[h];
                hop(&q, at, &why);
            }
            char name[96];
            snprintf(name, sizeof(name), "a no-cors POST %s, %s", posts[i].name, names ? "named" : "the standard's");
            strcpy(out, "<none>");
            (void)way_origin_header(&q.r, at, out, sizeof(out));
            expect_text(name, out, names ? posts[i].named : posts[i].standard);
        }
    // From https to loopback http, the downgrade the default policy hides,
    // and mode same-origin, which is judged as no-cors is (the kit's rq2 and
    // ffq2).
    for (int names = 0; names < 2; names++) {
        req(&q, "https://a.test/", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "", "http://127.0.0.1/x");
        q.r.post_names_origin = names;
        hop(&q, "http://127.0.0.1/x", &why);
        strcpy(out, "<none>");
        (void)way_origin_header(&q.r, "http://127.0.0.1/x", out, sizeof(out));
        expect_text("a no-cors POST from https to loopback http", out, names ? "https://a.test" : "null");
        req(&q, "https://a.test/", WAY_MODE_SAME_ORIGIN, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "", "https://a.test/x");
        q.r.policy = WAY_POLICY_NO_REFERRER;
        q.r.post_names_origin = names;
        hop(&q, "https://a.test/x", &why);
        strcpy(out, "<none>");
        (void)way_origin_header(&q.r, "https://a.test/x", out, sizeof(out));
        expect_text("a same-origin POST under no-referrer", out, names ? "https://a.test" : "null");
    }
    // An opaque page has no name to give whatever the agent, and a cors
    // request's is the standard's.
    req(&q, "data:text/html,", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "", "https://b.test/x");
    q.r.post_names_origin = true;
    hop(&q, "https://b.test/x", &why);
    expect("an opaque page's no-cors POST", way_origin_header(&q.r, "https://b.test/x", out, sizeof(out)) &&
           strcmp(out, "null") == 0, out);
    req(&q, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "POST", "", "https://a.test/x");
    hop(&q, "https://a.test/x", &why);
    way_redirect_follow(&q.r, 307, "https://a.test/x", "https://b.test/y", &drop);
    hop(&q, "https://b.test/y", &why);
    expect("a cors POST off its own host is still the standard's", way_origin_header(&q.r, "https://b.test/y", out, sizeof(out)) &&
           strcmp(out, "https://a.test") == 0, out);
    // 146: the preflight sends way_origin_header for its cors request, the
    // same call; proved on the wire by the scripted-page host.
}

// ── Who is asking: Fetch Metadata and the identity lines ────────────────

// The lines a hop to `to` carries, after stepping `m` to it.
static const char *hop_lines(way_metadata_t *m, const way_identity_t *id, const char *to, unsigned given)
{
    static char out[WAY_IDENTITY_MAX];
    way_origin_t o;
    way_origin_of(to, 0, &o);
    way_metadata_hop(m, &o);
    if (!way_identity_lines(id, m, &o, given, out, sizeof(out)))
        snprintf(out, sizeof(out), "<did not fit>");
    return out;
}

static way_metadata_t request_from(const char *page, way_dest_t dest, way_mode_t mode)
{
    way_metadata_t m;
    way_origin_t o;
    way_origin_of(page, 7, &o);
    way_metadata_request(&m, &o, dest, mode);
    return m;
}

// What a worker's script asks for carries the page's lines less the hints:
// the same block as a page's request for the same thing with the hints cut
// out of it, to its own origin, to another, on each hop of a redirect and
// with a preflight, which has none for either. `hinted` has hints.
static void requests_from_a_worker(const way_identity_t *hinted)
{
    static const struct {
        const char *what;
        way_dest_t dest;
        way_mode_t mode;
        const char *hops[3];
    } kAsked[] = {
        {"fetch, its own origin", WAY_DEST_EMPTY, WAY_MODE_CORS, {"https://a.test/x"}},
        {"fetch, another origin", WAY_DEST_EMPTY, WAY_MODE_CORS, {"https://b.test/x"}},
        {"fetch, no-cors", WAY_DEST_EMPTY, WAY_MODE_NO_CORS, {"https://b.test/x"}},
        {"fetch, redirected to another origin and back", WAY_DEST_EMPTY, WAY_MODE_CORS,
         {"https://a.test/r", "https://b.test/r", "https://a.test/x"}},
        {"importScripts", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS, {"https://a.test/lib.js"}},
        {"importScripts, redirected to another origin", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS,
         {"https://a.test/lib.js", "https://b.test/lib.js"}},
        {"fetch, an address that is not trustworthy", WAY_DEST_EMPTY, WAY_MODE_CORS, {"http://a.test/x"}},
    };
    size_t hints = strlen(hinted->hints);
    for (size_t i = 0; i < sizeof(kAsked) / sizeof(kAsked[0]); i++) {
        way_metadata_t page = request_from("https://a.test/p", kAsked[i].dest, kAsked[i].mode), worker = page;
        expect("from a worker: a request is a page's until its maker says", !page.from_worker, kAsked[i].what);
        worker.from_worker = true;
        for (size_t h = 0; h < 3 && kAsked[i].hops[h] != NULL; h++) {
            const char *to = kAsked[i].hops[h];
            char pages[WAY_IDENTITY_MAX], name[128];
            snprintf(pages, sizeof(pages), "%s", hop_lines(&page, hinted, to, 0));
            char *at = strstr(pages, hinted->hints);
            snprintf(name, sizeof(name), "from a worker: %s, hop %zu: a page's has the hints", kAsked[i].what, h + 1);
            expect(name, (at != NULL) == (strncmp(to, "https:", 6) == 0), pages);
            if (at != NULL)
                memmove(at, at + hints, strlen(at + hints) + 1);
            snprintf(name, sizeof(name), "from a worker: %s, hop %zu: the page's lines less the hints",
                     kAsked[i].what, h + 1);
            expect_text(name, hop_lines(&worker, hinted, to, 0), pages);
            way_metadata_t before = way_metadata_preflight(&page), pre = way_metadata_preflight(&worker);
            snprintf(pages, sizeof(pages), "%s", hop_lines(&before, hinted, to, 0));
            snprintf(name, sizeof(name), "from a worker: %s, hop %zu: a preflight is the page's", kAsked[i].what,
                     h + 1);
            expect_text(name, hop_lines(&pre, hinted, to, 0), pages);
        }
    }
}

static way_metadata_t navigation_from(way_initiator_t by, const char *page)
{
    way_metadata_t m;
    way_origin_t o;
    way_origin_of(page, 7, &o);
    way_metadata_navigation(&m, by, &o);
    return m;
}

// The value of `name` in a block of lines, or "<absent>".
static const char *line_value(const char *block, const char *name)
{
    static char value[256];
    size_t n = strlen(name);
    for (const char *p = block; *p != '\0';) {
        const char *end = strstr(p, "\r\n");
        if (end == NULL)
            break;
        if ((size_t)(end - p) > n + 2 && strncmp(p, name, n) == 0 && p[n] == ':' && p[n + 1] == ' ') {
            snprintf(value, sizeof(value), "%.*s", (int)(end - p - n - 2), p + n + 2);
            return value;
        }
        p = end + 2;
    }
    return "<absent>";
}

// One request as the PS.2 captures saw it (Chrome for Testing 159 and
// Firefox 161, 2026-12-12): a page of `page` asks with `method`, `mode` and
// `dest`, and follows the URL list `urls` (`preflight`: the preflight for
// its first URL instead). Each hop as "site mode dest origin", the Origin
// "<none>" where it sends none, the hops joined by " | ".
static const char *captured(const char *page, const char *method, way_mode_t mode, way_dest_t dest,
                            bool preflight, const char *const *urls, size_t n)
{
    static char out[1024];
    Req q;
    way_refusal_t why;
    req(&q, page, mode, WAY_CREDENTIALS_SAME_ORIGIN, method, "", urls[0]);
    way_metadata_t m = request_from(page, dest, mode);
    if (preflight)
        m = way_metadata_preflight(&m);
    size_t at = 0;
    out[0] = '\0';
    for (size_t i = 0; i < n && at < sizeof(out); i++) {
        bool drop;
        if (i > 0)
            way_redirect_follow(&q.r, 302, urls[i - 1], urls[i], &drop);
        hop(&q, urls[i], &why);
        char lines[WAY_IDENTITY_MAX], site[64], mode_text[64], origin[WAY_ORIGIN_TEXT_MAX];
        snprintf(lines, sizeof(lines), "%s", hop_lines(&m, NULL, urls[i], 0));
        snprintf(site, sizeof(site), "%s", line_value(lines, "Sec-Fetch-Site"));
        snprintf(mode_text, sizeof(mode_text), "%s", line_value(lines, "Sec-Fetch-Mode"));
        if (!way_origin_header(&q.r, urls[i], origin, sizeof(origin)))
            snprintf(origin, sizeof(origin), "<none>");
        at += (size_t)snprintf(out + at, sizeof(out) - at, "%s%s %s %s %s", i > 0 ? " | " : "", site, mode_text,
                               line_value(lines, "Sec-Fetch-Dest"), origin);
    }
    return out;
}

// The captures' table, row by row: page a.test, sibling api.a.test, a
// second sibling api2.a.test, another site b.test, all https. Chrome and
// Firefox agree on every row but the sibling-to-sibling chain's second
// hop, where Chrome says same-site and Firefox cross-site; yonder says
// same-site, as Chrome and Fetch Metadata's walk over the URL list do. The
// two chains show the two tests apart: Origin is `null` once a hop is not
// same-origin (the redirect-taint), while Sec-Fetch-Site stays same-site
// until a hop leaves the site.
static void captures(void)
{
    const char *own[] = {"https://a.test/v"};
    expect_text("captured: fetch own origin",
                captured("https://a.test/p", "GET", WAY_MODE_CORS, WAY_DEST_EMPTY, false, own, 1),
                "same-origin cors empty <none>");
    const char *sib[] = {"https://api.a.test/v"};
    expect_text("captured: fetch sibling",
                captured("https://a.test/p", "GET", WAY_MODE_CORS, WAY_DEST_EMPTY, false, sib, 1),
                "same-site cors empty https://a.test");
    expect_text("captured: preflight to sibling",
                captured("https://a.test/p", "PUT", WAY_MODE_CORS, WAY_DEST_EMPTY, true, sib, 1),
                "same-site cors empty https://a.test");
    expect_text("captured: the PUT after it",
                captured("https://a.test/p", "PUT", WAY_MODE_CORS, WAY_DEST_EMPTY, false, sib, 1),
                "same-site cors empty https://a.test");
    const char *pic[] = {"https://api.a.test/i.png"};
    expect_text("captured: picture from sibling",
                captured("https://a.test/p", "GET", WAY_MODE_NO_CORS, WAY_DEST_IMAGE, false, pic, 1),
                "same-site no-cors image <none>");
    const char *other[] = {"https://b.test/v"};
    expect_text("captured: fetch other site",
                captured("https://a.test/p", "GET", WAY_MODE_CORS, WAY_DEST_EMPTY, false, other, 1),
                "cross-site cors empty https://a.test");
    const char *away[] = {"https://api.a.test/1", "https://b.test/2", "https://api.a.test/3"};
    expect_text("captured: chain sibling, other site, sibling",
                captured("https://a.test/p", "GET", WAY_MODE_CORS, WAY_DEST_EMPTY, false, away, 3),
                "same-site cors empty https://a.test | cross-site cors empty null | cross-site cors empty null");
    const char *sibs[] = {"https://api.a.test/1", "https://api2.a.test/2"};
    expect_text("captured: chain sibling, second sibling",
                captured("https://a.test/p", "GET", WAY_MODE_CORS, WAY_DEST_EMPTY, false, sibs, 2),
                "same-site cors empty https://a.test | same-site cors empty null");
}

static void metadata(void)
{
    static const way_identity_t hinted = {.hints = "sec-ch-ua: \"B\";v=\"1\"\r\nsec-ch-ua-mobile: ?0\r\n",
                                          .language = "en-US,en;q=0.9"};
    way_metadata_t m;

    // Sec-Fetch-Site's four answers. Same site is the same scheme and the
    // same registrable domain, ports aside.
    m = request_from("https://a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("site: same-origin", line_value(hop_lines(&m, NULL, "https://a.test/i.png", false), "Sec-Fetch-Site"),
                "same-origin");
    m = request_from("https://a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("site: same-site", line_value(hop_lines(&m, NULL, "https://a.test:8443/i.png", false), "Sec-Fetch-Site"),
                "same-site");
    m = request_from("https://a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("site: cross-site", line_value(hop_lines(&m, NULL, "https://b.test/i.png", false), "Sec-Fetch-Site"),
                "cross-site");
    m = navigation_from(WAY_BY_BROWSER, "https://a.test/p");
    expect_text("site: none, typed", line_value(hop_lines(&m, NULL, "https://a.test/", false), "Sec-Fetch-Site"), "none");
    m = request_from("file:///page.html", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("site: an opaque page is cross-site to everything",
                line_value(hop_lines(&m, NULL, "https://a.test/", false), "Sec-Fetch-Site"), "cross-site");

    // The URL list: the furthest URL so far, whatever comes after it.
    m = request_from("https://a.test/p", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    hop_lines(&m, NULL, "https://a.test/1", false);
    hop_lines(&m, NULL, "https://b.test/2", false);
    expect_text("site: back on the origin after a cross-site hop stays cross-site",
                line_value(hop_lines(&m, NULL, "https://a.test/3", false), "Sec-Fetch-Site"), "cross-site");
    m = request_from("https://a.test/p", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    hop_lines(&m, NULL, "https://a.test:8443/1", false);
    expect_text("site: back on the origin after a same-site hop stays same-site",
                line_value(hop_lines(&m, NULL, "https://a.test/2", false), "Sec-Fetch-Site"), "same-site");
    m = request_from("https://a.test/p", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    hop_lines(&m, NULL, "https://a.test:8443/1", false);
    expect_text("site: same-site, then another site, is cross-site",
                line_value(hop_lines(&m, NULL, "https://c.test/2", false), "Sec-Fetch-Site"), "cross-site");
    m = request_from("https://a.test/p", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    hop_lines(&m, NULL, "https://c.test/1", false);
    expect_text("site: cross-site, then the same site, stays cross-site",
                line_value(hop_lines(&m, NULL, "https://a.test:8443/2", false), "Sec-Fetch-Site"), "cross-site");
    m = navigation_from(WAY_BY_BROWSER, "https://a.test/p");
    hop_lines(&m, NULL, "https://a.test/", false);
    expect_text("site: none stays none through a cross-site redirect",
                line_value(hop_lines(&m, NULL, "https://b.test/", false), "Sec-Fetch-Site"), "none");
    m = request_from("https://a.test/p", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    hop_lines(&m, NULL, "https://a.test/1", false);
    hop_lines(&m, NULL, "https://a.test/1", false);
    expect("site: a hop composed twice is described once", m.site == WAY_SITE_SAME_ORIGIN, NULL);

    // Sec-Fetch-Mode's four.
    m = navigation_from(WAY_BY_PERSON, "https://a.test/p");
    expect_text("mode: navigate", line_value(hop_lines(&m, NULL, "https://a.test/n", false), "Sec-Fetch-Mode"), "navigate");
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    expect_text("mode: cors", line_value(hop_lines(&m, NULL, "https://b.test/api", false), "Sec-Fetch-Mode"), "cors");
    m = request_from("https://a.test/p", WAY_DEST_STYLE, WAY_MODE_NO_CORS);
    expect_text("mode: no-cors", line_value(hop_lines(&m, NULL, "https://a.test/s.css", false), "Sec-Fetch-Mode"),
                "no-cors");
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_SAME_ORIGIN);
    expect_text("mode: same-origin", line_value(hop_lines(&m, NULL, "https://a.test/api", false), "Sec-Fetch-Mode"),
                "same-origin");

    // Sec-Fetch-Dest, for each destination a caller names.
    static const struct { way_dest_t dest; const char *token; } dests[] = {
        {WAY_DEST_EMPTY, "empty"}, {WAY_DEST_DOCUMENT, "document"}, {WAY_DEST_SCRIPT, "script"},
        {WAY_DEST_STYLE, "style"}, {WAY_DEST_IMAGE, "image"}, {WAY_DEST_FONT, "font"},
        {WAY_DEST_AUDIO, "audio"}, {WAY_DEST_VIDEO, "video"}, {WAY_DEST_IFRAME, "iframe"},
        {WAY_DEST_WORKER, "worker"}, {WAY_DEST_BEACON, "empty"}, {WAY_DEST_ICON, "image"},
    };
    for (size_t i = 0; i < sizeof(dests) / sizeof(dests[0]); i++) {
        m = request_from("https://a.test/p", dests[i].dest, WAY_MODE_NO_CORS);
        char name[64];
        snprintf(name, sizeof(name), "dest: %s", dests[i].token);
        expect_text(name, line_value(hop_lines(&m, NULL, "https://a.test/x", false), "Sec-Fetch-Dest"), dests[i].token);
    }

    // Sec-Fetch-User: a person's navigation, on every hop of it; never a
    // page's, never a request's.
    m = navigation_from(WAY_BY_BROWSER, "https://a.test/p");
    expect_text("user: typed", line_value(hop_lines(&m, NULL, "https://a.test/", false), "Sec-Fetch-User"), "?1");
    m = navigation_from(WAY_BY_PERSON, "https://a.test/p");
    expect_text("user: clicked", line_value(hop_lines(&m, NULL, "https://a.test/n", false), "Sec-Fetch-User"), "?1");
    expect_text("user: a clicked link's later hop keeps it (the same request, its user-activation unchanged)",
                line_value(hop_lines(&m, NULL, "https://b.test/n", false), "Sec-Fetch-User"), "?1");
    m = navigation_from(WAY_BY_PAGE, "https://a.test/p");
    expect_text("user: a page's own navigation has none",
                line_value(hop_lines(&m, NULL, "https://a.test/n", false), "Sec-Fetch-User"), "<absent>");
    expect_text("user: nor on its later hops", line_value(hop_lines(&m, NULL, "https://b.test/n", false), "Sec-Fetch-User"),
                "<absent>");
    m = request_from("https://a.test/p", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    m.activation = true;            // even a request told so: only a navigation says it
    expect_text("user: a script's request has none",
                line_value(hop_lines(&m, NULL, "https://a.test/s.js", false), "Sec-Fetch-User"), "<absent>");

    // The preflight's pair, and no hints with it.
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    way_origin_t b;
    way_origin_of("https://b.test/api", 0, &b);
    way_metadata_hop(&m, &b);
    way_metadata_t pre = way_metadata_preflight(&m);
    const char *pl = hop_lines(&pre, &hinted, "https://b.test/api", false);
    expect_text("preflight: mode cors", line_value(pl, "Sec-Fetch-Mode"), "cors");
    expect_text("preflight: dest empty", line_value(pl, "Sec-Fetch-Dest"), "empty");
    expect_text("preflight: the request's site", line_value(pl, "Sec-Fetch-Site"), "cross-site");
    expect_text("preflight: no client hints", line_value(pl, "sec-ch-ua"), "<absent>");

    // A worker's script: mode same-origin, its own destination, and no
    // client hints, as Chrome sends it.
    m = request_from("https://a.test/p", WAY_DEST_WORKER, WAY_MODE_SAME_ORIGIN);
    const char *wl = hop_lines(&m, &hinted, "https://a.test/w.js", false);
    expect_text("worker: its mode", line_value(wl, "Sec-Fetch-Mode"), "same-origin");
    expect_text("worker: its destination", line_value(wl, "Sec-Fetch-Dest"), "worker");
    expect_text("worker: no client hints", line_value(wl, "sec-ch-ua"), "<absent>");
    requests_from_a_worker(&hinted);
    expect_text("preflight: Accept-Language goes", line_value(pl, "Accept-Language"), "en-US,en;q=0.9");
    m = request_from("https://a.test/p", WAY_DEST_FONT, WAY_MODE_NO_CORS);
    pre = way_metadata_preflight(&m);
    expect("preflight: of any request, cors and empty", pre.mode == WAY_MODE_CORS && pre.dest == WAY_DEST_EMPTY, NULL);

    // Upgrade-Insecure-Requests: a document's only, on a plain-http hop too.
    m = navigation_from(WAY_BY_BROWSER, "https://a.test/p");
    expect_text("uir: a navigation", line_value(hop_lines(&m, NULL, "https://a.test/", false), "Upgrade-Insecure-Requests"),
                "1");
    m = navigation_from(WAY_BY_PERSON, "https://a.test/p");
    expect_text("uir: a navigation to plain http still asks",
                hop_lines(&m, NULL, "http://b.test/", false), "Upgrade-Insecure-Requests: 1\r\n");
    for (size_t i = 0; i < sizeof(dests) / sizeof(dests[0]); i++) {
        if (way_dest_navigates(dests[i].dest))
            continue;
        m = request_from("https://a.test/p", dests[i].dest, WAY_MODE_NO_CORS);
        char name[64];
        snprintf(name, sizeof(name), "uir: none for %s", dests[i].token);
        expect_text(name, line_value(hop_lines(&m, NULL, "https://a.test/x", false), "Upgrade-Insecure-Requests"),
                    "<absent>");
    }

    // A frame's navigation (way_metadata_frame): navigate, iframe, its site
    // against the initiator and tainted by a redirect as a page
    // navigation's, an upgrade asked, and no person's activation.
    way_origin_t parent;
    way_origin_of("https://a.test/p", 7, &parent);
    way_metadata_frame(&m, &parent);
    expect_text("frame: the whole of a same-origin frame's lines", hop_lines(&m, NULL, "https://a.test/f", false),
                "Upgrade-Insecure-Requests: 1\r\nSec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: navigate\r\n"
                "Sec-Fetch-Dest: iframe\r\n");
    expect("frame: written in a navigation's order", way_order_of(&m) == WAY_ORDER_NAVIGATE, NULL);
    expect_text("frame: a redirect across sites taints it", line_value(hop_lines(&m, NULL, "https://b.test/f", false),
                "Sec-Fetch-Site"), "cross-site");
    expect_text("frame: ...and coming back does not untaint it",
                line_value(hop_lines(&m, NULL, "https://a.test/g", false), "Sec-Fetch-Site"), "cross-site");
    way_metadata_frame(&m, &parent);
    m.activation = true;            // set by hand: way_metadata_frame never sets it (below)
    expect_text("frame: cross-site, and an activation said as a page navigation says one",
                hop_lines(&m, NULL, "https://b.test/f", false),
                "Upgrade-Insecure-Requests: 1\r\nSec-Fetch-Site: cross-site\r\nSec-Fetch-Mode: navigate\r\n"
                "Sec-Fetch-User: ?1\r\nSec-Fetch-Dest: iframe\r\n");
    way_metadata_frame(&m, &parent);
    expect("frame: way_metadata_frame gives no activation", !m.activation && !m.reload && !m.preflight, NULL);
    way_origin_t local;
    way_origin_of("file:///a.html", 0, &local);
    way_metadata_frame(&m, &local);
    expect_text("frame: a local page's frame is cross-site to the web",
                line_value(hop_lines(&m, NULL, "https://b.test/f", false), "Sec-Fetch-Site"), "cross-site");
    way_metadata_frame(&m, &parent);
    expect_text("frame: to plain http, the upgrade alone", hop_lines(&m, NULL, "http://b.test/f", false),
                "Upgrade-Insecure-Requests: 1\r\n");

    // Only a potentially trustworthy URL hears Fetch Metadata or the hints.
    m = request_from("https://a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("trust: plain http hears only the language", hop_lines(&m, &hinted, "http://b.test/i.png", false),
                "Accept-Language: en-US,en;q=0.9\r\n");
    m = request_from("http://127.0.0.1/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("trust: a loopback literal hears all of it", hop_lines(&m, &hinted, "http://127.0.0.1/i.png", false),
                "sec-ch-ua: \"B\";v=\"1\"\r\nsec-ch-ua-mobile: ?0\r\nSec-Fetch-Site: same-origin\r\n"
                "Sec-Fetch-Mode: no-cors\r\nSec-Fetch-Dest: image\r\nAccept-Language: en-US,en;q=0.9\r\n");
    m = request_from("http://localhost/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("trust: the name localhost does not (way_url_trustworthy's rule)",
                hop_lines(&m, &hinted, "http://localhost/i.png", false), "Accept-Language: en-US,en;q=0.9\r\n");
    m = navigation_from(WAY_BY_BROWSER, "https://a.test/p");
    hop_lines(&m, &hinted, "http://a.test/", false);
    expect_text("trust: an http hop that redirects to https hears all of it there",
                hop_lines(&m, &hinted, "https://a.test/", false),
                "sec-ch-ua: \"B\";v=\"1\"\r\nsec-ch-ua-mobile: ?0\r\nUpgrade-Insecure-Requests: 1\r\n"
                "Sec-Fetch-Site: none\r\nSec-Fetch-Mode: navigate\r\nSec-Fetch-User: ?1\r\nSec-Fetch-Dest: document\r\n"
                "Accept-Language: en-US,en;q=0.9\r\n");

    // A page's own Accept-Language stands alone; no identity, no lines of it.
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    expect_text("language: a page's own is not doubled",
                line_value(hop_lines(&m, &hinted, "https://a.test/api", WAY_GIVEN_LANGUAGE), "Accept-Language"),
                "<absent>");
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    expect_text("identity: none, only the request's lines", hop_lines(&m, NULL, "https://a.test/api", false),
                "Sec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty\r\n");

    // Priority, the preset's per destination: a row's value or none, last
    // of the lines, on a plain-http hop too; a preflight takes the empty
    // destination's.
    static const way_identity_t prioritised = {
        .language = "en",
        .priority = {[WAY_DEST_EMPTY] = "u=4", [WAY_DEST_DOCUMENT] = "u=0, i", [WAY_DEST_SCRIPT] = "u=2",
                     [WAY_DEST_STYLE] = "u=3", [WAY_DEST_IMAGE] = "u=5, i", [WAY_DEST_IFRAME] = "u=1, i",
                     [WAY_DEST_BEACON] = "u=6", [WAY_DEST_ICON] = "u=6"}};
    static const char *const rows[] = {"u=4",      "u=0, i",   "u=2",      "u=3",    "u=5, i",
                                       "<absent>", "<absent>", "<absent>", "u=1, i", "<absent>",
                                       "u=6",      "u=6"};
    _Static_assert(sizeof(rows) / sizeof(rows[0]) == WAY_DESTS, "a row's answer for each destination");
    for (size_t i = 0; i < sizeof(dests) / sizeof(dests[0]); i++) {
        m = dests[i].dest == WAY_DEST_DOCUMENT ? navigation_from(WAY_BY_PERSON, "https://a.test/p")
                                               : request_from("https://a.test/p", dests[i].dest, WAY_MODE_NO_CORS);
        char name[64];
        snprintf(name, sizeof(name), "priority: %s's row", dests[i].token);
        expect_text(name, line_value(hop_lines(&m, &prioritised, "https://a.test/x", false), "Priority"),
                    rows[dests[i].dest]);
    }
    m = request_from("https://a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("priority: last, on plain http too", hop_lines(&m, &prioritised, "http://b.test/i.png", false),
                "Accept-Language: en\r\nPriority: u=5, i\r\n");
    m = request_from("https://a.test/p", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    pre = way_metadata_preflight(&m);
    expect_text("priority: a preflight's is the empty destination's",
                line_value(hop_lines(&pre, &prioritised, "https://b.test/s.js", false), "Priority"), "u=4");
    m = request_from("https://a.test/p", WAY_DEST_BEACON, WAY_MODE_CORS);
    pre = way_metadata_preflight(&m);
    expect_text("priority: a beacon's preflight's too",
                line_value(hop_lines(&pre, &prioritised, "https://b.test/s", false), "Priority"), "u=4");
    expect_text("dest: a beacon's preflight's is empty",
                line_value(hop_lines(&pre, &prioritised, "https://b.test/s", false), "Sec-Fetch-Dest"), "empty");
    expect("order: a beacon's preflight is a preflight", way_order_of(&pre) == WAY_ORDER_PREFLIGHT, NULL);
    // Over HTTP/2 it is asked for by the request's own row (Chrome's).
    expect("priority: the preflight of a beacon is still a beacon's to HTTP/2", pre.dest == WAY_DEST_BEACON, NULL);
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    expect_text("priority: a page's own is not doubled, and the language still goes",
                hop_lines(&m, &prioritised, "http://a.test/api", WAY_GIVEN_PRIORITY), "Accept-Language: en\r\n");
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    expect_text("given: both of a page's own stand alone",
                hop_lines(&m, &prioritised, "http://a.test/api", WAY_GIVEN_PRIORITY | WAY_GIVEN_LANGUAGE), "");
    m = request_from("https://a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("priority: a preset without a table sends none",
                line_value(hop_lines(&m, &hinted, "https://a.test/i.png", false), "Priority"), "<absent>");

    // HOW ONE ORIGIN STANDS TO ANOTHER (way_origin_site), by the
    // public-suffix list: each class. Two names under one private suffix
    // of the list are tools/test_way_suffix_host.c's, which picks the
    // suffix from the list's own text.
    static const struct { const char *a, *b; way_site_t want; const char *name; } kin[] = {
        {"https://www.a.test/", "https://www.a.test/x", WAY_SITE_SAME_ORIGIN, "the same origin"},
        {"https://www.a.test/", "https://www.a.test:8443/", WAY_SITE_SAME_SITE, "the same host, another port"},
        {"https://www.a.test/", "http://www.a.test/", WAY_SITE_CROSS_SITE, "the same host, another scheme"},
        {"https://www.a.test/", "https://www.b.test/", WAY_SITE_CROSS_SITE, "two registrable domains"},
        {"https://a.test/", "https://b.a.test.evil/", WAY_SITE_CROSS_SITE, "a name inside another's tail"},
        {"https://www.a.test/", "https://static.a.test/", WAY_SITE_SAME_SITE, "sibling subdomains"},
        {"https://a.test/", "https://www.a.test/", WAY_SITE_SAME_SITE, "a host and its subdomain"},
        {"https://x.a.test/", "https://y.b.a.test/", WAY_SITE_SAME_SITE, "deeper siblings"},
        {"https://www.a.test/", "http://static.a.test/", WAY_SITE_CROSS_SITE, "siblings, another scheme"},
        {"https://a.example.co.uk/", "https://b.example.co.uk/", WAY_SITE_SAME_SITE, "siblings under co.uk"},
        {"https://example.co.uk/", "https://other.co.uk/", WAY_SITE_CROSS_SITE, "two names under co.uk"},
        {"https://co.uk/", "https://example.co.uk/", WAY_SITE_CROSS_SITE, "a public suffix and a name under it"},
        {"https://example.com/", "https://example.com./", WAY_SITE_CROSS_SITE, "a trailing dot is another host"},
        {"https://10.1.2.3/", "https://11.1.2.3/", WAY_SITE_CROSS_SITE, "two IPv4 literals sharing a tail"},
        {"https://10.1.2.3/", "https://www.2.3/", WAY_SITE_CROSS_SITE, "an IPv4 literal and a name"},
        {"http://intranet/", "http://other/", WAY_SITE_CROSS_SITE, "two single-label hosts"},
        // An ending the list does not name is a public suffix of one label
        // (its `*` rule), so a single label is a site alone.
        {"http://intranet/", "http://www.intranet/", WAY_SITE_CROSS_SITE, "a single label and a name under it"},
        {"file:///x", "https://a.test/", WAY_SITE_CROSS_SITE, "an opaque origin"},
    };
    for (size_t i = 0; i < sizeof(kin) / sizeof(kin[0]); i++) {
        way_origin_t a, b;
        way_origin_of(kin[i].a, 7, &a);
        way_origin_of(kin[i].b, 0, &b);
        char name[96];
        snprintf(name, sizeof(name), "site known: %s", kin[i].name);
        // Tuples, but for the one case about an opaque origin: a URL that
        // did not parse would answer by the opaque rule, not its own.
        bool tuples = (!a.opaque && !b.opaque) || strncmp(kin[i].a, "file:", 5) == 0;
        expect(name, tuples && way_origin_site(&a, &b) == kin[i].want && way_origin_site(&b, &a) == kin[i].want,
               NULL);
    }
    // os64's URL grammar refuses an IPv6 literal today, so the origin is
    // made by hand: its site is itself, whatever tail it shares.
    way_origin_t six_a = {.scheme = "https", .host = "::ffff:10.1.2.3", .port = 443};
    way_origin_t six_b = {.scheme = "https", .host = "::ffff:11.1.2.3", .port = 443};
    expect("site known: two IPv6 literals sharing a tail", way_origin_site(&six_a, &six_b) == WAY_SITE_CROSS_SITE,
           NULL);
    // A sibling subdomain is same-site, and its request carries all of
    // Fetch Metadata in the places any request's lines take.
    m = request_from("https://www.a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("sibling: a sibling's picture", hop_lines(&m, &hinted, "https://static.a.test/i.png", false),
                "sec-ch-ua: \"B\";v=\"1\"\r\nsec-ch-ua-mobile: ?0\r\nSec-Fetch-Site: same-site\r\n"
                "Sec-Fetch-Mode: no-cors\r\nSec-Fetch-Dest: image\r\nAccept-Language: en-US,en;q=0.9\r\n");
    // Chrome's three lines for a page's cors fetch to its sibling
    // subdomain, as captured for this slice: dest empty, mode cors,
    // site same-site.
    m = request_from("https://www.a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    expect_text("sibling: a cors fetch, as Chrome sends it", hop_lines(&m, NULL, "https://api.a.test/v", false),
                "Sec-Fetch-Site: same-site\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty\r\n");
    m = navigation_from(WAY_BY_PERSON, "https://www.a.test/p");
    expect_text("sibling: a person's link to a sibling", hop_lines(&m, NULL, "https://static.a.test/", false),
                "Upgrade-Insecure-Requests: 1\r\nSec-Fetch-Site: same-site\r\nSec-Fetch-Mode: navigate\r\n"
                "Sec-Fetch-User: ?1\r\nSec-Fetch-Dest: document\r\n");
    m = request_from("https://www.a.test/p", WAY_DEST_SCRIPT, WAY_MODE_NO_CORS);
    expect_text("sibling: a same-origin request starts same-origin",
                line_value(hop_lines(&m, NULL, "https://www.a.test/1", false), "Sec-Fetch-Site"), "same-origin");
    expect_text("sibling: a hop to a sibling is same-site",
                line_value(hop_lines(&m, NULL, "https://static.a.test/2", false), "Sec-Fetch-Site"), "same-site");
    expect_text("sibling: and back on the origin it stays same-site",
                line_value(hop_lines(&m, NULL, "https://www.a.test/3", false), "Sec-Fetch-Site"), "same-site");
    expect_text("sibling: a hop to another site is cross-site",
                line_value(hop_lines(&m, NULL, "https://www.b.test/4", false), "Sec-Fetch-Site"), "cross-site");
    m = request_from("https://example.co.uk/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect_text("sibling: two names under co.uk are cross-site",
                line_value(hop_lines(&m, NULL, "https://other.co.uk/i.png", false), "Sec-Fetch-Site"), "cross-site");
    m = navigation_from(WAY_BY_BROWSER, "https://www.a.test/p");
    expect_text("sibling: the browser's own navigation is none, wherever it goes",
                line_value(hop_lines(&m, NULL, "https://static.a.test/", false), "Sec-Fetch-Site"), "none");

    // The browser's Reload: the preset's Cache-Control first, on any hop;
    // never on a preflight, never for a preset without one.
    static const way_identity_t reloads = {.language = "en", .fresh_cache_control = "max-age=0"};
    m = navigation_from(WAY_BY_PERSON, "https://a.test/p");
    m.reload = true;
    expect_text("reload: the preset's Cache-Control leads",
                hop_lines(&m, &reloads, "http://a.test/clicked", false),
                "Cache-Control: max-age=0\r\nUpgrade-Insecure-Requests: 1\r\nAccept-Language: en\r\n");
    m.reload = false;
    expect_text("reload: not on another navigation",
                line_value(hop_lines(&m, &reloads, "http://a.test/clicked", false), "Cache-Control"), "<absent>");
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    m.reload = true;
    pre = way_metadata_preflight(&m);
    expect("reload: a preflight is no reload", !pre.reload, NULL);
    m = navigation_from(WAY_BY_PERSON, "https://a.test/p");
    m.reload = true;
    expect_text("reload: a preset without the line sends none",
                line_value(hop_lines(&m, &hinted, "http://a.test/x", false), "Cache-Control"), "<absent>");
    // A navigation that began as a form's POST says it too, once.
    m = navigation_from(WAY_BY_PAGE, "https://a.test/p");
    m.posted = true;
    expect_text("posted: the preset's Cache-Control leads",
                hop_lines(&m, &reloads, "http://a.test/s", false),
                "Cache-Control: max-age=0\r\nUpgrade-Insecure-Requests: 1\r\nAccept-Language: en\r\n");
    m.reload = true;
    expect_text("posted: and once on its Reload",
                hop_lines(&m, &reloads, "http://a.test/s", false),
                "Cache-Control: max-age=0\r\nUpgrade-Insecure-Requests: 1\r\nAccept-Language: en\r\n");

    // A NAVIGATION'S POST NAMES ITS PAGE (ORIGIN.md § 11): the rows Chrome
    // 159 gave (the kit's origin_c1, origin_c2 and origin_c1b). "-": none.
    static const struct { const char *name, *page; way_initiator_t by; const char *to; bool left; const char *want; } names[] = {
        {"its own host", "https://a.test/p", WAY_BY_PAGE, "https://a.test/s", false, "https://a.test"},
        {"a person's press", "https://a.test/p", WAY_BY_PERSON, "https://a.test/s", false, "https://a.test"},
        {"another site", "https://a.test:8443/p", WAY_BY_PAGE, "https://b.test/s", false, "https://a.test:8443"},
        {"http to http", "http://a.test/p", WAY_BY_PAGE, "http://b.test/s", false, "http://a.test"},
        {"http to https", "http://a.test/p", WAY_BY_PAGE, "https://a.test/s", false, "http://a.test"},
        {"https to http", "https://a.test/p", WAY_BY_PAGE, "http://a.test/s", false, "null"},
        {"a load that left the asked origin", "https://a.test/p", WAY_BY_PAGE, "https://b.test/s", true, "null"},
        {"the same, come back", "https://a.test/p", WAY_BY_PAGE, "https://a.test/s", true, "null"},
        {"an opaque document", "data:text/html,", WAY_BY_PAGE, "https://a.test/s", false, "null"},
        {"nobody's document", "https://a.test/p", WAY_BY_BROWSER, "https://a.test/s", false, "-"},
        {"nobody's document, a load that left", "https://a.test/p", WAY_BY_BROWSER, "https://a.test/s", true, "-"},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        char name[96], said[WAY_ORIGIN_TEXT_MAX] = "-";
        way_origin_t to;
        way_origin_of(names[i].to, 0, &to);
        m = navigation_from(names[i].by, names[i].page);
        if (!way_navigation_origin(&m, WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, names[i].left, &to, said,
                                   sizeof(said)))
            snprintf(said, sizeof(said), "-");
        snprintf(name, sizeof(name), "a navigation's origin: %s", names[i].name);
        expect_text(name, said, names[i].want);
        // One that hides its page names nobody, wherever it goes.
        if (!way_navigation_origin(&m, WAY_POLICY_NO_REFERRER, names[i].left, &to, said, sizeof(said)))
            snprintf(said, sizeof(said), "-");
        snprintf(name, sizeof(name), "a navigation's origin, hidden: %s", names[i].name);
        expect_text(name, said, names[i].want[0] == '-' ? "-" : "null");
    }
    // And by the policy it goes under, from https://a.test/p (the kit's
    // co1-origin; the last row is the default's, said by nobody).
    static const struct { way_policy_t policy; const char *name, *to; bool left; const char *want; } hides[] = {
        {WAY_POLICY_NO_REFERRER, "no-referrer, its own host", "https://a.test/s", false, "null"},
        {WAY_POLICY_NO_REFERRER, "no-referrer, another site", "https://b.test/s", false, "null"},
        {WAY_POLICY_SAME_ORIGIN, "same-origin, its own host", "https://a.test/s", false, "https://a.test"},
        {WAY_POLICY_SAME_ORIGIN, "same-origin, its host's other port", "https://a.test:8443/s", false, "null"},
        {WAY_POLICY_UNSAFE_URL, "unsafe-url, another site", "https://b.test/s", false, "https://a.test"},
        {WAY_POLICY_UNSAFE_URL, "unsafe-url, a load that left", "https://b.test/s", true, "null"},
        {WAY_POLICY_UNSAID, "unsaid, https to http", "http://a.test/s", false, "null"},
    };
    for (size_t i = 0; i < sizeof(hides) / sizeof(hides[0]); i++) {
        char name[96], said[WAY_ORIGIN_TEXT_MAX] = "-";
        way_origin_t to;
        way_origin_of(hides[i].to, 0, &to);
        m = navigation_from(WAY_BY_PAGE, "https://a.test/p");
        if (!way_navigation_origin(&m, hides[i].policy, hides[i].left, &to, said, sizeof(said)))
            snprintf(said, sizeof(said), "-");
        snprintf(name, sizeof(name), "a navigation's origin under %s", hides[i].name);
        expect_text(name, said, hides[i].want);
    }

    // Too little room: nothing, not part of it.
    m = navigation_from(WAY_BY_BROWSER, "https://a.test/p");
    way_origin_t a;
    way_origin_of("https://a.test/", 0, &a);
    char small[64];
    expect("room: what does not fit is refused whole",
           !way_identity_lines(&hinted, &m, &a, false, small, sizeof(small)) && small[0] == '\0', small);
    char exact[WAY_IDENTITY_MAX];
    way_identity_lines(&hinted, &m, &a, false, exact, sizeof(exact));
    size_t need = strlen(exact) + 1;
    expect("room: exactly enough is enough", way_identity_lines(&hinted, &m, &a, false, exact, need), NULL);
    expect("room: a byte short is not", !way_identity_lines(&hinted, &m, &a, false, exact, need - 1), NULL);
}

// The kind of request a preset orders its lines for, and the preset's
// answers for one with none of them.
static void orders(void)
{
    way_metadata_t m = navigation_from(WAY_BY_PAGE, "https://a.test/p");
    expect("order: a navigation, whoever asked", way_order_of(&m) == WAY_ORDER_NAVIGATE, NULL);
    m = request_from("https://a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect("order: a picture is no-cors", way_order_of(&m) == WAY_ORDER_NO_CORS, NULL);
    m = request_from("https://a.test/p", WAY_DEST_FONT, WAY_MODE_NO_CORS);
    expect("order: a font, asked no-cors, is no-cors", way_order_of(&m) == WAY_ORDER_NO_CORS, NULL);
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_NO_CORS);
    expect("order: a no-cors fetch is no-cors", way_order_of(&m) == WAY_ORDER_NO_CORS, NULL);
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    expect("order: a cors fetch is cors", way_order_of(&m) == WAY_ORDER_CORS, NULL);
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_SAME_ORIGIN);
    expect("order: a same-origin fetch orders as a cors one", way_order_of(&m) == WAY_ORDER_CORS, NULL);
    way_metadata_t p = way_metadata_preflight(&m);
    expect("order: its preflight is a preflight", way_order_of(&p) == WAY_ORDER_PREFLIGHT, NULL);
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_NO_CORS);
    p = way_metadata_preflight(&m);
    expect("order: any request's preflight is one", way_order_of(&p) == WAY_ORDER_PREFLIGHT, NULL);
    m = request_from("https://a.test/p", WAY_DEST_WORKER, WAY_MODE_SAME_ORIGIN);
    expect("order: a worker's script is a worker's", way_order_of(&m) == WAY_ORDER_WORKER, NULL);

    static const way_identity_t some = {
        .accept = {[WAY_DEST_IMAGE] = "image/png"}, .keep_alive = true,
        .order = {[WAY_ORDER_CORS] = "Origin, Accept", [WAY_ORDER_PREFLIGHT] = "Accept"},
    };
    m = request_from("https://a.test/p", WAY_DEST_EMPTY, WAY_MODE_CORS);
    p = way_metadata_preflight(&m);
    expect_text("order: the preset's for the kind", way_identity_order(&some, &m), "Origin, Accept");
    expect_text("order: ...and its preflight's", way_identity_order(&some, &p), "Accept");
    m = request_from("https://a.test/p", WAY_DEST_WORKER, WAY_MODE_SAME_ORIGIN);
    expect_text("order: a worker's script with no row of its own takes the cors row", way_identity_order(&some, &m),
                "Origin, Accept");
    static const way_identity_t worker_row = {.order = {[WAY_ORDER_CORS] = "Origin", [WAY_ORDER_WORKER] = "Accept"}};
    expect_text("order: ...and with one, its own", way_identity_order(&worker_row, &m), "Accept");
    m = request_from("https://a.test/p", WAY_DEST_IMAGE, WAY_MODE_NO_CORS);
    expect("order: none named, none given", way_identity_order(&some, &m) == NULL, NULL);
    expect("order: no preset, no order", way_identity_order(NULL, &m) == NULL, NULL);
    expect_text("accept: the preset's for the destination", way_identity_accept(&some, WAY_DEST_IMAGE), "image/png");
    expect("accept: a frame's row is its own", way_identity_accept(&some, WAY_DEST_IFRAME) == NULL, NULL);
    expect("accept: none named, none given", way_identity_accept(&some, WAY_DEST_STYLE) == NULL, NULL);
    expect("accept: no preset, none", way_identity_accept(NULL, WAY_DEST_IMAGE) == NULL, NULL);
    expect("accept: past the destinations, none", way_identity_accept(&some, WAY_DESTS) == NULL, NULL);
    expect("keep-alive: the preset's", way_identity_keep_alive(&some), NULL);
    expect("keep-alive: no preset, none", !way_identity_keep_alive(NULL), NULL);

    // The preset's HTTP/2 half: a destination's own weight and line, the
    // fetch row's for one with none, and nothing from no preset.
    way_identity_t h2 = {.h2 = (const struct os64_fetch_h2 *)&h2, .http1 = true};
    h2.h2_weight[WAY_DEST_EMPTY] = 220;
    h2.h2_weight[WAY_DEST_IMAGE] = 183;
    h2.h2_priority[WAY_DEST_EMPTY] = "u=1, i";
    h2.h2_priority[WAY_DEST_IMAGE] = "u=2, i";
    const struct os64_fetch_h2 *greeting = NULL;
    uint32_t weight = 0;
    const char *priority = NULL;
    bool http1 = false;
    way_identity_h2(&h2, WAY_DEST_IMAGE, &greeting, &weight, &priority, &http1);
    expect("h2: the destination's own weight and line",
           greeting == h2.h2 && weight == 183 && priority != NULL && strcmp(priority, "u=2, i") == 0 && http1, NULL);
    way_identity_h2(&h2, WAY_DEST_FONT, &greeting, &weight, &priority, &http1);
    expect("h2: a destination with none takes the fetch row's",
           weight == 220 && priority != NULL && strcmp(priority, "u=1, i") == 0, NULL);
    way_identity_h2(&h2, WAY_DESTS, &greeting, &weight, &priority, &http1);
    expect("h2: past the destinations, the greeting and no weight or line",
           greeting == h2.h2 && weight == 0 && priority == NULL, NULL);
    way_identity_h2(NULL, WAY_DEST_IMAGE, &greeting, &weight, &priority, &http1);
    expect("h2: no preset, none of it", greeting == NULL && weight == 0 && priority == NULL && !http1, NULL);
    way_identity_h2(&h2, WAY_DEST_IMAGE, NULL, NULL, NULL, NULL);       // any out may be NULL
}

// THE CHROME AGENT: which agents are Chrome's, and the brand list each
// major version gives, as three Chromes sent it: 156 (WIRE.md's W1
// captures), 157 (HTTP2.md's capture C1) and 158 (navigator.userAgentData
// in CHROME_LIKE.md's reference capture).
static void chrome_agent(void)
{
    static const struct { const char *agent; unsigned major; } agents[] = {
        {"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
         "Chrome/158.0.0.0 Safari/537.36", 158},
        {"Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/9 Safari/537.36", 9},
        {"Chrome/120", 120},
        {"Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:158.0) Gecko/20100101 Firefox/158.0", 0},
        {"Mozilla/5.0 (iPhone; CPU iPhone OS 18_6 like Mac OS X) AppleWebKit/605.1.15 "
         "(KHTML, like Gecko) Version/26.0 Mobile/15E148 Safari/604.1", 0},
        {"yonder/1.0 (os64)", 0}, {"Chrome/", 0}, {"Chrome/x.0", 0}, {"Chrome/0.1", 0}, {"Chrome/123456.0", 0},
        {"Chrome/12a", 0}, {"NotChrome/ Chrome/77.1", 77}, {"", 0}, {NULL, 0},
    };
    for (size_t i = 0; i < sizeof(agents) / sizeof(agents[0]); i++)
        expect("chrome: the major version, or 0 for another agent",
               way_chrome_major(agents[i].agent) == agents[i].major, agents[i].agent);
    static const struct { unsigned major; const char *list; } lists[] = {
        {156, "\"Not:A-Brand\";v=\"8\", \"Chromium\";v=\"156\", \"Google Chrome\";v=\"156\""},
        {157, "\"Not-A.Brand\";v=\"99\", \"Google Chrome\";v=\"157\", \"Chromium\";v=\"157\""},
        {158, "\"Chromium\";v=\"158\", \"Not.A/Brand\";v=\"24\", \"Google Chrome\";v=\"158\""},
    };
    for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); i++) {
        char list[96];
        size_t n = way_chrome_brand_list(lists[i].major, list, sizeof(list));
        expect_text("chrome: the brand list Chrome sent", list, lists[i].list);
        expect("chrome: its length", n == strlen(lists[i].list), list);
        expect("chrome: exactly enough room", way_chrome_brand_list(lists[i].major, list, n + 1) == n, NULL);
        expect("chrome: a byte short is refused whole",
               way_chrome_brand_list(lists[i].major, list, n) == 0 && list[0] == '\0', NULL);
    }
    // Every major version names each brand once, the made-up one beside
    // Chrome's two at their version.
    for (unsigned major = 1; major < 400; major++) {
        way_brand_t b[WAY_CHROME_BRANDS];
        way_chrome_brands(major, b);
        unsigned chromium = 0, chrome = 0, made = 0;
        for (int i = 0; i < WAY_CHROME_BRANDS; i++) {
            chromium += strcmp(b[i].brand, "Chromium") == 0 && b[i].version == major;
            chrome += strcmp(b[i].brand, "Google Chrome") == 0 && b[i].version == major;
            made += strncmp(b[i].brand, "Not", 3) == 0 && strcmp(b[i].brand + 6, "Brand") == 0 &&
                    b[i].brand[4] == 'A' && (b[i].version == 8 || b[i].version == 99 || b[i].version == 24);
        }
        if (chromium != 1 || chrome != 1 || made != 1) {
            expect("chrome: each brand once", false, NULL);
            break;
        }
    }
    char none[1] = {'x'};
    expect("chrome: no room, nothing", way_chrome_brand_list(158, none, 0) == 0 && none[0] == 'x', NULL);
}

static void referrers(void)
{
    struct { way_policy_t p; const char *from, *to, *want; } cases[] = {
        {WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, "https://a.test/p?q#f", "https://a.test/x", "https://a.test/p?q"},
        {WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, "https://a.test/p?q", "https://b.test/x", "https://a.test/"},
        {WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, "https://a.test/p", "http://b.test/x", NULL},
        {WAY_POLICY_NO_REFERRER, "https://a.test/p", "https://a.test/x", NULL},
        {WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE, "https://a.test/p", "https://b.test/x", "https://a.test/p"},
        {WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE, "https://a.test/p", "http://b.test/x", NULL},
        {WAY_POLICY_SAME_ORIGIN, "https://a.test/p", "https://a.test/x", "https://a.test/p"},
        {WAY_POLICY_SAME_ORIGIN, "https://a.test/p", "https://b.test/x", NULL},
        {WAY_POLICY_ORIGIN, "https://a.test/p", "http://b.test/x", "https://a.test/"},
        {WAY_POLICY_STRICT_ORIGIN, "https://a.test/p", "https://a.test/x", "https://a.test/"},
        {WAY_POLICY_STRICT_ORIGIN, "https://a.test/p", "http://a.test/x", NULL},
        {WAY_POLICY_ORIGIN_WHEN_CROSS_ORIGIN, "https://a.test/p", "https://a.test/x", "https://a.test/p"},
        {WAY_POLICY_ORIGIN_WHEN_CROSS_ORIGIN, "https://a.test/p", "http://b.test/x", "https://a.test/"},
        {WAY_POLICY_UNSAFE_URL, "https://a.test/p", "http://b.test/x", "https://a.test/p"},
        {WAY_POLICY_UNSAFE_URL, "file:///p", "http://b.test/x", NULL},
        {WAY_POLICY_UNSAFE_URL, "", "http://b.test/x", NULL},
        // What a document with no address of its own is told
        // (document.referrer), from an https page and from an http one.
        {WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, "https://a.test/p", "about:srcdoc", NULL},
        {WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, "http://a.test/p", "about:srcdoc", "http://a.test/"},
        {WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE, "https://a.test/p", "data:text/html,x", NULL},
        {WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE, "http://a.test/p", "data:text/html,x", "http://a.test/p"},
        {WAY_POLICY_STRICT_ORIGIN, "https://a.test/p", "about:blank", NULL},
        {WAY_POLICY_ORIGIN, "https://a.test/p", "about:blank", "https://a.test/"},
        {WAY_POLICY_SAME_ORIGIN, "http://a.test/p", "about:blank", NULL},
        {WAY_POLICY_ORIGIN_WHEN_CROSS_ORIGIN, "https://a.test/p", "about:blank", "https://a.test/"},
        {WAY_POLICY_UNSAFE_URL, "https://a.test/p", "about:blank", "https://a.test/p"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        way_origin_t to;
        way_origin_of(cases[i].to, 0, &to);
        char out[512];
        bool got = way_referrer_for(cases[i].p, cases[i].from, &to, out, sizeof(out));
        char name[96];
        snprintf(name, sizeof(name), "referrer %zu", i);
        if (cases[i].want == NULL)
            expect(name, !got, out);
        else
            expect_text(name, got ? out : "<none>", cases[i].want);
    }
    way_origin_t home;
    way_origin_of("https://a.test/x", 0, &home);
    char from[5000];
    int n = snprintf(from, sizeof(from), "https://a.test/");
    memset(from + n, 'p', 4200);
    from[WAY_REFERER_BYTES] = '\0';
    char out[8300];
    expect("referrer of 4096 bytes goes whole", way_referrer_for(WAY_POLICY_UNSAFE_URL, from, &home, out, sizeof(out)) &&
           strcmp(out, from) == 0, NULL);
    from[WAY_REFERER_BYTES] = 'p';
    from[WAY_REFERER_BYTES + 1] = '\0';
    expect("referrer past 4096 bytes is its origin", way_referrer_for(WAY_POLICY_UNSAFE_URL, from, &home, out, sizeof(out)) &&
           strcmp(out, "https://a.test/") == 0, NULL);
    way_referer_t r;
    way_referer_start(&r, from, WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN);
    expect_text("and a fetch's too", way_referer_hop(&r, &home), "https://a.test/");
    /* A page past OS64_URL_REF_MAX, which no os64_url_t holds, still has an
     * origin, and the policy is judged by it: none goes on a downgrade. */
    char far[OS64_URL_REF_MAX + 1024];
    n = snprintf(far, sizeof(far), "https://a.test:8443?q=");
    memset(far + n, 'p', sizeof(far) - 1 - (size_t)n);
    far[sizeof(far) - 1] = '\0';
    way_origin_t clear, own;
    way_origin_of("http://a.test/x", 0, &clear);
    way_origin_of("https://a.test:8443/x", 0, &own);
    expect("referrer past what a URL holds is its origin", way_referrer_for(WAY_POLICY_SAME_ORIGIN, far, &own, out, sizeof(out)) &&
           strcmp(out, "https://a.test:8443/") == 0, out);
    expect("and names nothing on a downgrade",
           !way_referrer_for(WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, far, &clear, out, sizeof(out)), out);
    /* Room for the origin and not its last byte is no room. */
    char tight[sizeof("https://a.test/")];
    expect("an origin that just fits", way_referrer_for(WAY_POLICY_ORIGIN, "https://a.test/p", &home, tight, sizeof(tight)) &&
           strcmp(tight, "https://a.test/") == 0, NULL);
    expect("one that does not", !way_referrer_for(WAY_POLICY_ORIGIN, "https://a.test/p", &home, tight, sizeof(tight) - 1), NULL);
}

// Each policy by where the request goes: the page itself's origin, another,
// and an http address from an https page (Chrome 159's table; F the whole
// address, O the origin, - nothing).
static void referrer_table(void)
{
    static const char *const kWant[WAY_POLICY_UNSAID + 1] = {
        [WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN] = "FOO--",
        [WAY_POLICY_NO_REFERRER] = "-----",
        [WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE] = "FFF--",
        [WAY_POLICY_SAME_ORIGIN] = "F----",
        [WAY_POLICY_ORIGIN] = "OOOOO",
        [WAY_POLICY_STRICT_ORIGIN] = "OOO--",
        [WAY_POLICY_ORIGIN_WHEN_CROSS_ORIGIN] = "FOOOO",
        [WAY_POLICY_UNSAFE_URL] = "FFFFF",
        [WAY_POLICY_UNSAID] = "FOO--",
    };
    // A loopback host's http is http: Chrome sends nothing there either.
    static const char *const kTo[] = {"https://a.test/x", "https://s.a.test/x", "https://b.test/x", "http://b.test/x",
                                      "http://localhost/x"};
    for (int p = 0; p <= WAY_POLICY_UNSAID; p++)
        for (size_t i = 0; i < sizeof(kTo) / sizeof(kTo[0]); i++) {
            way_origin_t to;
            way_origin_of(kTo[i], 0, &to);
            way_referer_t r;
            way_referer_start(&r, "https://a.test/p?q#f", (way_policy_t)p);
            const char *got = way_referer_hop(&r, &to);
            char name[96], first[64];
            snprintf(name, sizeof(name), "referrer policy \"%s\" to %s", way_policy_name((way_policy_t)p), kTo[i]);
            expect_text(name, got, kWant[p][i] == 'F' ? "https://a.test/p?q" : kWant[p][i] == 'O' ? "https://a.test/" : "");
            snprintf(first, sizeof(first), "%s", got);
            expect_text("...and the same asked again", way_referer_hop(&r, &to), first);
        }
    // A port is part of the origin.
    way_origin_t port;
    way_referer_t r;
    way_origin_of("http://a.test:8080/z", 0, &port);
    way_referer_start(&r, "http://a.test:8080/p", WAY_POLICY_UNSAID);
    expect_text("referrer to its own port", way_referer_hop(&r, &port), "http://a.test:8080/p");
    way_origin_of("http://a.test/z", 0, &port);
    way_referer_start(&r, "http://a.test:8080/p", WAY_POLICY_UNSAID);
    expect_text("referrer to another port", way_referer_hop(&r, &port), "http://a.test:8080/");
    // http is no downgrade from http, loopback or not.
    way_origin_t far;
    way_origin_of("http://b.test/x", 0, &far);
    char out[64];
    expect("referrer from loopback http to http", way_referrer_for(WAY_POLICY_STRICT_ORIGIN, "http://localhost/p", &far, out,
                                                                    sizeof(out)) && strcmp(out, "http://localhost/") == 0, out);
}

// One fetch's Referer over its redirects. `heard` is each redirect's
// Referrer-Policy line, NULL for none.
static void referrer_hops(void)
{
#define HOPS 3
    static const struct { const char *name; way_policy_t p; const char *to[HOPS], *heard[HOPS], *want[HOPS], *told; } kRows[] = {
        {"cut at a far hop, home again under the origin", WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN,
         {"https://b.test/", "https://a.test/z"}, {NULL}, {"https://a.test/", "https://a.test/"}, "https://a.test/"},
        {"nothing once, nothing after", WAY_POLICY_SAME_ORIGIN,
         {"https://b.test/", "https://a.test/z"}, {"unsafe-url"}, {"", ""}, ""},
        {"a redirect's word is the next hop's", WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN,
         {"https://a.test/r", "https://a.test/z"}, {"origin"}, {"https://a.test/p?q", "https://a.test/"}, "https://a.test/"},
        {"the last word it knows", WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN,
         {"https://a.test/r", "https://b.test/z"}, {"unsafe-url, no-referrer, nonsense"}, {"https://a.test/p?q", ""}, ""},
        {"no word it knows changes nothing", WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE,
         {"https://a.test/r", "https://b.test/z"}, {"nonsense"}, {"https://a.test/p?q", "https://a.test/p?q"},
         "https://a.test/p?q"},
        {"a word loosened goes on the wire and not into document.referrer", WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN,
         {"https://a.test/r", "https://b.test/z"}, {"unsafe-url"}, {"https://a.test/p?q", "https://a.test/p?q"},
         "https://a.test/"},
        {"a word stays for the hops after it", WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN,
         {"https://a.test/r", "https://a.test/s", "https://b.test/z"}, {"same-origin", NULL},
         {"https://a.test/p?q", "https://a.test/p?q", ""}, ""},
    };
    for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++) {
        way_referer_t r;
        way_referer_start(&r, "https://a.test/p?q#f", kRows[i].p);
        way_origin_t to = {0};
        for (int h = 0; h < HOPS && kRows[i].to[h] != NULL; h++) {
            if (h > 0 && kRows[i].heard[h - 1] != NULL)
                way_referer_hear(&r, "Referrer-Policy", 15, kRows[i].heard[h - 1], strlen(kRows[i].heard[h - 1]));
            way_origin_of(kRows[i].to[h], 0, &to);
            expect_text(kRows[i].name, way_referer_hop(&r, &to), kRows[i].want[h]);
        }
        char out[64];
        expect_text(kRows[i].name, way_referer_told(&r, &to, out, sizeof(out)) ? out : "", kRows[i].told);
    }
#undef HOPS
    way_referer_t r;
    way_origin_t home;
    way_origin_of("https://a.test/", 0, &home);
    way_referer_start(&r, "https://a.test/p", WAY_POLICY_UNSAFE_URL);
    way_referer_hop(&r, &home);
    expect("no line heard, no word", r.heard == WAY_POLICY_UNSAID, NULL);
    way_referer_hear(&r, "referrer-policy", 15, "origin", 6);
    way_referer_hear(&r, "Referrer-Policy", 15, "x", 1);
    way_referer_hear(&r, "Referrer", 8, "unsafe-url", 10);
    expect("the last word known of several lines", r.heard == WAY_POLICY_ORIGIN, NULL);
    way_referer_hear(&r, "Referrer-Policy", 15, NULL, 0);
    expect_text("a line too long to read sends nothing on", way_referer_hop(&r, &home), "");
    way_referer_start(&r, "file:///p", WAY_POLICY_UNSAFE_URL);
    expect_text("a page from disk names nothing", way_referer_hop(&r, &home), "");
    way_referer_start(&r, NULL, WAY_POLICY_UNSAFE_URL);
    expect_text("no page names nothing", way_referer_hop(&r, &home), "");
    way_referer_start(&r, "https://a.test:443/p", WAY_POLICY_SAME_ORIGIN);
    expect("the default port spelled is the same origin", way_referer_hop(&r, &home)[0] != '\0', NULL);
}

// The words a page writes a policy in, by who writes them.
static void policy_words(void)
{
    static const struct { const char *word; way_policy_t plain, meta, picture; } kWords[] = {
        {"no-referrer", WAY_POLICY_NO_REFERRER, WAY_POLICY_NO_REFERRER, WAY_POLICY_NO_REFERRER},
        {"UNSAFE-url", WAY_POLICY_UNSAFE_URL, WAY_POLICY_UNSAFE_URL, WAY_POLICY_UNSAFE_URL},
        {"Never", WAY_POLICY_UNSAID, WAY_POLICY_NO_REFERRER, WAY_POLICY_NO_REFERRER},
        {"default", WAY_POLICY_UNSAID, WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, WAY_POLICY_UNSAID},
        {"always", WAY_POLICY_UNSAID, WAY_POLICY_UNSAFE_URL, WAY_POLICY_UNSAID},
        {"origin-when-crossorigin", WAY_POLICY_UNSAID, WAY_POLICY_ORIGIN_WHEN_CROSS_ORIGIN, WAY_POLICY_UNSAID},
        {"", WAY_POLICY_UNSAID, WAY_POLICY_UNSAID, WAY_POLICY_UNSAID},
        {" origin", WAY_POLICY_UNSAID, WAY_POLICY_UNSAID, WAY_POLICY_UNSAID},
        {"origin, no-referrer", WAY_POLICY_UNSAID, WAY_POLICY_UNSAID, WAY_POLICY_UNSAID},
        {NULL, WAY_POLICY_UNSAID, WAY_POLICY_UNSAID, WAY_POLICY_UNSAID},
    };
    for (size_t i = 0; i < sizeof(kWords) / sizeof(kWords[0]); i++)
        expect("a page's word", way_policy_written(WAY_POLICY_WRITER_PLAIN, kWords[i].word) == kWords[i].plain &&
                                    way_policy_written(WAY_POLICY_WRITER_META, kWords[i].word) == kWords[i].meta &&
                                    way_policy_written(WAY_POLICY_WRITER_PICTURE, kWords[i].word) == kWords[i].picture,
               kWords[i].word);
    expect("a word over the document's", way_policy_or(WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, WAY_POLICY_NO_REFERRER) ==
                                             WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, NULL);
    expect("no word leaves the document's", way_policy_or(WAY_POLICY_UNSAID, WAY_POLICY_NO_REFERRER) == WAY_POLICY_NO_REFERRER,
           NULL);
    expect("neither known is the default", way_policy_or((way_policy_t)99, WAY_POLICY_UNSAID) ==
                                               WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN, NULL);
    // A POST's Origin under no word is the default's: never more.
    Req q;
    req(&q, "https://a.test/", WAY_MODE_NO_CORS, WAY_CREDENTIALS_INCLUDE, "POST", "", "http://b.test/");
    q.r.policy = WAY_POLICY_UNSAID;
    char out[64];
    expect("an unsaid policy names no origin to http", way_origin_header(&q.r, "http://b.test/", out, sizeof(out)) &&
                                                            strcmp(out, "null") == 0, out);
}

// ── Mixed content ───────────────────────────────────────────────────────

static bool mixed(const char *page, const char *url)
{
    way_origin_t o;
    way_origin_of(page, 3, &o);
    return way_mixed_blocked(&o, url);
}

static void mixed_content(void)
{
    expect("147 https page, http URL", mixed("https://a.test/", "http://a.test/"), NULL);
    expect("147 https page, https URL", !mixed("https://a.test/", "https://a.test/"), NULL);
    expect("148 loopback literals", !mixed("https://a.test/", "http://127.0.0.1/") && !mixed("https://a.test/", "http://127.9.9.9:8080/"), NULL);
    expect("148 localhost is not (stated choice)", mixed("https://a.test/", "http://localhost/"), NULL);
    expect("148 other loopback spellings are not", mixed("https://a.test/", "http://127.1/") &&
           mixed("https://a.test/", "http://0127.0.0.1/") && mixed("https://a.test/", "http://127.0.0.1.5/") &&
           mixed("https://a.test/", "http://127.0.0.256/") && mixed("https://a.test/", "http://128.0.0.1/"), NULL);
    expect("149 data:", !mixed("https://a.test/", "data:,x"), NULL);
    expect("149 about:blank and about:srcdoc are trustworthy, nothing else of about:",
           way_url_trustworthy("about:blank") && way_url_trustworthy("about:srcdoc") &&
           way_url_trustworthy("ABOUT:blank") && !way_url_trustworthy("about:blank?x") &&
           !way_url_trustworthy("about:config") &&
           !way_url_trustworthy("about:") && !mixed("https://a.test/", "about:blank"), NULL);
    Req blank;
    way_refusal_t blank_why;
    req(&blank, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "about:blank");
    expect("149 an https page's fetch of about:blank is refused for its scheme, not as mixed",
           hop(&blank, "about:blank", &blank_why) == WAY_HOP_REFUSED && blank_why == WAY_REFUSE_SCHEME, NULL);
    expect("150 http page", !mixed("http://a.test/", "http://b.test/"), NULL);
    expect("150 file page", !mixed("file:///x", "http://b.test/"), NULL);
    Req q;
    way_refusal_t why;
    bool drop;
    req(&q, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "https://a.test/r");
    hop(&q, "https://a.test/r", &why);
    expect("151 refused as a downgrade", way_redirect_follow(&q.r, 302, "https://a.test/r", "http://b.test/", &drop) ==
           WAY_FOLLOW_REFUSED, NULL);
    req(&q, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    expect("151 and blocked at the hop", hop(&q, "http://b.test/", &why) == WAY_HOP_REFUSED && why == WAY_REFUSE_MIXED, NULL);
    // 152: an opaque page (a sandboxed frame's) prohibits nothing by its
    // own origin, and is prohibited when its context prohibits mixed
    // content (Mixed Content § 4.3: an https document holding it, or an
    // https page it was made for), which the caller says; a trustworthy
    // address still goes.
    req(&q, "data:text/html,x", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    expect("152 opaque page alone", q.r.origin.opaque && hop(&q, "http://b.test/", &why) == WAY_HOP_OPAQUE, NULL);
    req(&q, "data:text/html,x", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://b.test/");
    q.r.prohibits_mixed = true;
    expect("152 under an https ancestor, blocked",
           hop(&q, "http://b.test/", &why) == WAY_HOP_REFUSED && why == WAY_REFUSE_MIXED, NULL);
    req(&q, "data:text/html,x", WAY_MODE_NO_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "GET", "", "http://127.0.0.1/");
    q.r.prohibits_mixed = true;
    expect("152 and loopback still goes", hop(&q, "http://127.0.0.1/", &why) == WAY_HOP_OPAQUE, NULL);
}

// ── The work a page or a server sizes ───────────────────────────────────

// origin.c counts its comparisons and line reads here (its step()). Each
// case below builds the largest input the callers allow, or past it, and
// holds the count to a multiple of n log n: a walk that went quadratic
// would pass the bound by an order of magnitude, and no clock is read.
uint64_t way_origin_steps;

static uint64_t log2_of(uint64_t n)
{
    uint64_t l = 1;
    while (n >>= 1)
        l++;
    return l;
}

static void bound(const char *name, uint64_t steps, uint64_t n, uint64_t per)
{
    char detail[96];
    snprintf(detail, sizeof(detail), "%llu steps for n = %llu", (unsigned long long)steps, (unsigned long long)n);
    expect(name, steps <= per * n * log2_of(n), detail);
}

static void bounds(void)
{
    // A request of distinct unsafe names filling an 8 KiB block (the job's
    // cap, about 740 of them): sorted once, not once per name.
    static char block[16384];
    size_t used = 0;
    int n = 0;
    while (used + 16 < 8192) {
        used += (size_t)snprintf(block + used, sizeof(block) - used, "X-%04d: 1\r\n", 9999 - n);
        n++;
    }
    static char names[16384];
    way_origin_steps = 0;
    int32_t got = way_cors_unsafe_names(block, used, names, sizeof(names));
    expect("bounds: every name", got == n, NULL);
    bound("bounds: unsafe names are n log n", way_origin_steps, (uint64_t)n, 8);

    // The preflight judged with every one of those names against an answer
    // listing WAY_CORS_LIST_MAX names.
    static char answer[65536];
    size_t a = (size_t)snprintf(answer, sizeof(answer),
                                "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n"
                                "Access-Control-Allow-Headers: ");
    for (int i = 0; i < WAY_CORS_LIST_MAX; i++)
        a += (size_t)snprintf(answer + a, sizeof(answer) - a, "%sx-%04d", i ? "," : "", 9999 - i);
    a += (size_t)snprintf(answer + a, sizeof(answer) - a, "\r\n");
    Req *q = calloc(1, sizeof(Req) + sizeof(block));
    way_refusal_t why;
    req(q, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "", "https://b.test/r");
    q->r.headers = block;
    q->r.headers_len = used;
    hop(q, "https://b.test/r", &why);
    way_response_t r = resp(200, answer);
    uint32_t age;
    way_origin_steps = 0;
    bool judged = way_preflight_judge(&q->r, &r, &age);
    expect("bounds: every name is in the answer", judged, NULL);
    bound("bounds: a preflight judgement is n log n", way_origin_steps, (uint64_t)(n + WAY_CORS_LIST_MAX), 16);

    // A list past the cap is a list that does not parse.
    char *longer = malloc(sizeof(answer));
    size_t l = (size_t)snprintf(longer, sizeof(answer), "Access-Control-Allow-Origin: https://a.test\r\n"
                                                        "Access-Control-Allow-Methods: PUT, ");
    for (int i = 0; i <= WAY_CORS_LIST_MAX; i++)
        l += (size_t)snprintf(longer + l, sizeof(answer) - l, "M%d,", i);
    snprintf(longer + l, sizeof(answer) - l, "\r\n");
    Req small;
    req(&small, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "", "https://b.test/r");
    hop(&small, "https://b.test/r", &why);
    small.r.headers = small.headers;
    r = resp(200, longer);
    expect("bounds: a list past WAY_CORS_LIST_MAX grants nothing", !way_preflight_judge(&small.r, &r, &age), NULL);
    free(longer);

    // The filter: the most lines a head has (HTTP_HEADERS_MAX, 128) against
    // an exposed list at the cap.
    static char head[65536];
    size_t h = (size_t)snprintf(head, sizeof(head), "Access-Control-Expose-Headers: ");
    for (int i = 0; i < WAY_CORS_LIST_MAX; i++)
        h += (size_t)snprintf(head + h, sizeof(head) - h, "%sx-%04d", i ? "," : "", i);
    h += (size_t)snprintf(head + h, sizeof(head) - h, "\r\n");
    for (int i = 0; i < 127; i++)
        h += (size_t)snprintf(head + h, sizeof(head) - h, "X-%04d: v\r\n", i * 7);
    r = resp(200, head);
    static char out[65536];
    way_origin_steps = 0;
    size_t kept = way_response_headers(&small.r, WAY_TYPE_CORS, &r, out, sizeof(out));
    expect("bounds: exposed lines kept", kept != SIZE_MAX && strstr(out, "X-0007: v\r\n") != NULL, NULL);
    bound("bounds: the filter is n log n", way_origin_steps, 128 + WAY_CORS_LIST_MAX, 16);

    // The cache full, then an answer at both lists' caps stored into it.
    way_preflight_t *c = way_preflight_new();
    for (int i = 0; i < WAY_PREFLIGHT_ENTRIES_MAX; i++) {
        char u[64];
        snprintf(u, sizeof(u), "https://b.test/%d", i);
        way_response_t one = resp(200, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT\r\n");
        way_preflight_store(c, &small.r, u, &one, 600, 0);
    }
    size_t m = (size_t)snprintf(answer, sizeof(answer), "Access-Control-Allow-Origin: https://a.test\r\n"
                                                        "Access-Control-Allow-Methods: ");
    for (int i = 0; i < WAY_CORS_LIST_MAX; i++)
        m += (size_t)snprintf(answer + m, sizeof(answer) - m, "%sM%d", i ? "," : "", i);
    m += (size_t)snprintf(answer + m, sizeof(answer) - m, "\r\nAccess-Control-Allow-Headers: ");
    for (int i = 0; i < WAY_CORS_LIST_MAX; i++)
        m += (size_t)snprintf(answer + m, sizeof(answer) - m, "%sx-%d", i ? "," : "", i);
    snprintf(answer + m, sizeof(answer) - m, "\r\n");
    r = resp(200, answer);
    way_origin_steps = 0;
    way_preflight_store(c, &small.r, "https://b.test/big", &r, 600, 1);
    expect("bounds: the cache stays at its cap", way_preflight_count(c) == WAY_PREFLIGHT_ENTRIES_MAX, NULL);
    // Each of the 2,048 grants scans the cap's worth of grants once: linear
    // in the answer, with the cap as its constant.
    uint64_t grants = 2 * WAY_CORS_LIST_MAX;
    char detail[96];
    snprintf(detail, sizeof(detail), "%llu steps", (unsigned long long)way_origin_steps);
    expect("bounds: storing is linear in the answer", way_origin_steps <= grants * (WAY_PREFLIGHT_ENTRIES_MAX * 3 + 64), detail);
    way_origin_steps = 0;
    q->r.headers = block;
    way_preflight_needed(c, &q->r, "https://b.test/big", 2);
    snprintf(detail, sizeof(detail), "%llu steps", (unsigned long long)way_origin_steps);
    expect("bounds: asking is linear in the request", way_origin_steps <= (uint64_t)n * (WAY_PREFLIGHT_ENTRIES_MAX * 3 + 64), detail);
    way_preflight_free(c);
    free(q);

    // MIME and the forbidden-header split are single passes over their text.
    static char mime_text[70000];
    size_t t = (size_t)snprintf(mime_text, sizeof(mime_text), "text/plain");
    while (t + 16 < sizeof(mime_text))
        t += (size_t)snprintf(mime_text + t, sizeof(mime_text) - t, ";a=\"b;c\"");
    char e[WAY_MIME_ESSENCE_MAX], cs[WAY_MIME_CHARSET_MAX];
    way_origin_steps = 0;
    expect("bounds: a long MIME type parses", way_mime_parse(mime_text, t, e, sizeof(e), cs, sizeof(cs)), NULL);
    bound("bounds: MIME parsing is linear", way_origin_steps, t, 2);
}

// ── Every allocation failed in turn ─────────────────────────────────────

// What allocates: an origin (the parsed URL), a referrer, the cache's keys
// and grants. Each answer under a failed allocation must be the one that
// grants nothing, and nothing may leak.
static void sweep(void)
{
    for (size_t n = 1; n < 64; n++) {
        size_t base = live;
        allocations = 0;
        fail_at = n;
        way_origin_t o;
        way_origin_of("https://a.test/", 0, &o);
        bool origin_ok = o.opaque || strcmp(o.host, "a.test") == 0;
        bool port = way_port_bad("http://b.test:8080/");     // unreadable reads as bad
        Req q;
        way_refusal_t why;
        req(&q, "https://a.test/", WAY_MODE_CORS, WAY_CREDENTIALS_SAME_ORIGIN, "PUT", "", "https://b.test/r");
        way_hop_t h = hop(&q, "https://b.test/r", &why);
        way_referer_t asker;
        way_referer_start(&asker, "https://a.test/p", WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN);
        way_origin_t far = {.scheme = "https", .host = "b.test", .port = 443};
        const char *referer = way_referer_hop(&asker, &far);
        expect("sweep: a Referer is what it would be or nothing",
               referer[0] == '\0' || strcmp(referer, "https://a.test/") == 0, referer);
        way_preflight_t *c = way_preflight_new();
        if (c != NULL) {
            way_response_t r = resp(200, "Access-Control-Allow-Origin: https://a.test\r\nAccess-Control-Allow-Methods: PUT, PATCH\r\n");
            way_preflight_store(c, &q.r, "https://b.test/r", &r, 60, 0);
            int32_t kept = way_preflight_count(c);
            bool need = way_preflight_needed(c, &q.r, "https://b.test/r", 1);
            way_preflight_clear(c, &q.r, "https://b.test/r");
            // A grant that was not kept is asked for again; one kept for an
            // origin that read as opaque answers a different key, and asks too.
            expect("sweep: a cache that kept nothing asks again", kept > 0 || need, NULL);
            expect("sweep: clear empties it", way_preflight_count(c) == 0 || h != WAY_HOP_CORS, NULL);
            way_preflight_free(c);
        }
        fail_at = 0;
        (void)port;
        char name[64];
        snprintf(name, sizeof(name), "sweep %zu: origin", n);
        expect(name, origin_ok, NULL);
        snprintf(name, sizeof(name), "sweep %zu: a hop refused or judged", n);
        expect(name, h == WAY_HOP_CORS || h == WAY_HOP_REFUSED, NULL);
        snprintf(name, sizeof(name), "sweep %zu: nothing leaked", n);
        expect(name, live == base, NULL);
        if (allocations < n)
            break;
    }
}

// Referrer-Policy as a response sends it (Referrer Policy § 8.1).
static void policy_headers(void)
{
    static const struct { const char *block; int32_t want; } k[] = {
        {"Content-Type: text/javascript\r\n", -1},
        {"Referrer-Policy: no-referrer\r\n", WAY_POLICY_NO_REFERRER},
        {"referrer-policy: Unsafe-URL\r\n", WAY_POLICY_UNSAFE_URL},
        {"Referrer-Policy: \r\n", -1},
        {"Referrer-Policy: never\r\n", -1},
        {"Referrer-Policy: origin, same-origin ,made-up\r\n", WAY_POLICY_SAME_ORIGIN},
        {"Referrer-Policy: origin\r\nX: y\r\nReferrer-Policy: strict-origin\r\n", WAY_POLICY_STRICT_ORIGIN},
        {"Referrer-Policy: origin no-referrer\r\n", -1},
        {"Referrer-Policy: strict-origin-when-cross-origin\r\n", WAY_POLICY_STRICT_ORIGIN_WHEN_CROSS_ORIGIN},
        {"Referrer-Policy: no-referrer-when-downgrade,,\r\n", WAY_POLICY_NO_REFERRER_WHEN_DOWNGRADE},
        {"Referrer-Policy: origin-when-cross-origin\r\n", WAY_POLICY_ORIGIN_WHEN_CROSS_ORIGIN},
    };
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        way_policy_t got = (way_policy_t)99;
        bool named = way_policy_of_headers(k[i].block, strlen(k[i].block), &got);
        expect("a Referrer-Policy header", named == (k[i].want >= 0) && (int32_t)got == (named ? k[i].want : 99), k[i].block);
    }
}

int main(void)
{
    policy_headers();
    origins();
    methods_and_headers();
    mime();
    response_names();
    main_fetch();
    preflight();
    cache();
    redirect_taint();
    credentials();
    cors_check();
    response_types();
    origin_headers();
    metadata();
    captures();
    orders();
    chrome_agent();
    referrers();
    referrer_table();
    referrer_hops();
    policy_words();
    mixed_content();
    bounds();
    sweep();
    expect("nothing leaked", live == 0, NULL);
    printf("way origin: %d checks, %d failed\n", checks, failures);
    return failures != 0 ? 1 : 0;
}
