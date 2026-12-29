// test_frame_policy_host.c — libway's framing policy (way/frame_policy.h)
// on the host, under the sanitizers.
//
// THE TABLE is the decision table of the slice's design: one row per rule of
// HTML § 7.7 (X-Frame-Options, rows X), CSP Level 3's parsing (C) and
// frame-ancestors matching (S), Mixed Content (M), the bounds (B), the
// unreadable lines and blocks (U) and the address before any fetch (N),
// each row's id naming the rule it holds. Origins are written as URLs,
// "opq" for an opaque one of its own and "opq-same" for one opaque origin
// wherever it is written; a chain is nearest first, and an address row's
// chain is the documents' addresses too. Then the verdict names, the out-of-memory case of the
// mixed-content hop, and a fuzz loop over cut and garbled header blocks,
// each in a buffer of exactly its own length so a read one byte past it is
// ASan's report, each judged twice to the same answer, and a block cut
// inside a line never allowed where the whole block refused.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "way/frame_policy.h"

// ── Allocation, and failing it on purpose ───────────────────────────────

static size_t allocations, fail_at;

void *os64_malloc(size_t size)
{
    allocations++;
    if (fail_at != 0 && allocations >= fail_at)
        return NULL;
    return malloc(size != 0 ? size : 1);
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
    free(ptr);
}

// origin.c's preflight cache takes a lock that yields; nothing here contends.
void os64_yield(void)
{
}

// libos64's printf family is linked for os64_snprintf; nothing prints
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

// ── Origins ─────────────────────────────────────────────────────────────

static uint64_t next_opaque = 100;

static void origin(const char *url, way_origin_t *out)
{
    if (strcmp(url, "opq") == 0)
        way_origin_of("about:blank", next_opaque++, out);
    else if (strcmp(url, "opq-same") == 0)
        way_origin_of("about:blank", 7, out);
    else
        way_origin_of(url, 0, out);
}

#define CHAIN_MAX 12

static size_t chain(const char *const *urls, way_origin_t *out)
{
    size_t n = 0;
    while (n < CHAIN_MAX && urls[n] != NULL) {
        origin(urls[n], &out[n]);
        n++;
    }
    return n;
}

// ── The table ───────────────────────────────────────────────────────────

typedef enum { FRAMING, MIXED, BOUNDS, ADDRESS } kind_t;

typedef struct {
    const char *id;
    kind_t kind;
    const char *headers;            // FRAMING: the block
    const char *omitted;            // FRAMING: names too long to read
    const char *frame;              // FRAMING: the response URL; NULL is https://a.test/
    const char *chain[CHAIN_MAX];   // FRAMING, MIXED, ADDRESS (for ADDRESS, the addresses too)
    const char *url;                // MIXED, ADDRESS
    bool prohibited;                // MIXED: a document the chain cannot say prohibits
    size_t depth, frames;           // BOUNDS
    way_frame_verdict_t want;
    // ADDRESS: an origin of the chain other than its address's, by index
    // (an about:blank document holds its creator's origin).
    const char *origins[CHAIN_MAX];
} row_t;

#define A "https://a.test/"
#define B "https://b.test/"
#define XFO(v) "X-Frame-Options: " v "\r\n"
#define CSP(v) "Content-Security-Policy: " v "\r\n"
#define RO(v) "Content-Security-Policy-Report-Only: " v "\r\n"
#define FA(list) CSP("frame-ancestors " list)

#define OK WAY_FRAME_ALLOWED
#define DENY WAY_FRAME_XFO_DENY
#define SAME WAY_FRAME_XFO_SAMEORIGIN
#define CONFLICT WAY_FRAME_XFO_CONFLICT
#define ANC WAY_FRAME_ANCESTORS
#define UNREAD WAY_FRAME_UNREADABLE

static const row_t kRows[] = {
    // X: X-Frame-Options. HTML § 7.7 "check a navigation response's
    // adherence to X-Frame-Options"; Fetch § 2.2.2 get, decode, and split.
    {"X1 no header", FRAMING, "Content-Type: text/html\r\n", NULL, NULL, {B}, .want = OK},
    {"X2 DENY", FRAMING, XFO("DENY"), NULL, NULL, {A}, .want = DENY},
    {"X3 deny lowercased", FRAMING, XFO("deny"), NULL, NULL, {A}, .want = DENY},
    {"X3 DeNy lowercased", FRAMING, XFO("DeNy"), NULL, NULL, {A}, .want = DENY},
    {"X4 SAMEORIGIN, chain of one same", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {A}, .want = OK},
    {"X4 SAMEORIGIN, chain of three same", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {A, A, A}, .want = OK},
    {"X5 SAMEORIGIN, the top differs", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {A, B}, .want = SAME},
    {"X5 SAMEORIGIN, a middle differs", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {A, B, A}, .want = SAME},
    {"X6 SAMEORIGIN, the parent differs", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {B, A}, .want = SAME},
    {"X7 SAMEORIGIN, another scheme", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {"http://a.test/"}, .want = SAME},
    {"X7 SAMEORIGIN, another port", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {"https://a.test:8443/"}, .want = SAME},
    {"X7 SAMEORIGIN, the default port written", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {"https://a.test:443/"}, .want = OK},
    {"X8 SAMEORIGIN, an opaque ancestor", FRAMING, XFO("SAMEORIGIN"), NULL, NULL, {"opq"}, .want = SAME},
    {"X9 ALLOWALL alone", FRAMING, XFO("ALLOWALL"), NULL, NULL, {B}, .want = OK},
    {"X10 ALLOW-FROM is not implemented", FRAMING, XFO("ALLOW-FROM https://b.test/"), NULL, NULL, {B}, .want = OK},
    {"X11 a lone invalid value", FRAMING, XFO("INVALID"), NULL, NULL, {B}, .want = OK},
    {"X12 an empty value", FRAMING, XFO(""), NULL, NULL, {B}, .want = OK},
    {"X12 two empty lines", FRAMING, XFO("") XFO(""), NULL, NULL, {B}, .want = OK},
    {"X13 SAMEORIGIN twice in a list", FRAMING, XFO("SAMEORIGIN, SAMEORIGIN"), NULL, NULL, {A}, .want = OK},
    {"X13 SAMEORIGIN twice in a list, refused", FRAMING, XFO("SAMEORIGIN, SAMEORIGIN"), NULL, NULL, {B}, .want = SAME},
    {"X13 SAMEORIGIN on two lines, either case", FRAMING, XFO("SAMEORIGIN") XFO("sameorigin"), NULL, NULL, {A, A}, .want = OK},
    {"X14 SAMEORIGIN, DENY", FRAMING, XFO("SAMEORIGIN, DENY"), NULL, NULL, {A}, .want = CONFLICT},
    {"X14 SAMEORIGIN and DENY on two lines", FRAMING, XFO("SAMEORIGIN") XFO("DENY"), NULL, NULL, {A}, .want = CONFLICT},
    {"X15 SAMEORIGIN with a trailing comma", FRAMING, XFO("SAMEORIGIN,"), NULL, NULL, {A}, .want = CONFLICT},
    {"X16 SAMEORIGIN, ALLOWALL", FRAMING, XFO("SAMEORIGIN, ALLOWALL"), NULL, NULL, {A}, .want = CONFLICT},
    {"X17 SAMEORIGIN, INVALID", FRAMING, XFO("SAMEORIGIN, INVALID"), NULL, NULL, {A}, .want = CONFLICT},
    {"X18 ALLOWALL, INVALID", FRAMING, XFO("ALLOWALL, INVALID"), NULL, NULL, {B}, .want = CONFLICT},
    {"X18 ALLOWALL with a trailing comma", FRAMING, XFO("ALLOWALL,"), NULL, NULL, {B}, .want = CONFLICT},
    {"X19 INVALID, INVALID", FRAMING, XFO("INVALID, INVALID"), NULL, NULL, {B}, .want = OK},
    {"X19 two different invalid values", FRAMING, XFO("A, B"), NULL, NULL, {B}, .want = OK},
    {"X19 a spaced and a plain invalid value", FRAMING, XFO("AB CD, E"), NULL, NULL, {B}, .want = OK},
    {"X20 DENY on two lines", FRAMING, XFO("DENY") XFO("DENY"), NULL, NULL, {A}, .want = DENY},
    {"X21 tabs and spaces around values", FRAMING, XFO("\tDENY ,  DENY\t"), NULL, NULL, {A}, .want = DENY},
    {"X21 a space inside a value", FRAMING, XFO("DE NY"), NULL, NULL, {A}, .want = OK},
    {"X21 a long run of spaces after a keyword", FRAMING, XFO("DENY                         , DENY"), NULL, NULL, {A}, .want = DENY},
    {"X22 a quoted DENY keeps its quotes", FRAMING, XFO("\"DENY\""), NULL, NULL, {A}, .want = OK},
    {"X22 a comma inside quotes is the value's", FRAMING, XFO("\"a,b\", DENY"), NULL, NULL, {A}, .want = CONFLICT},
    {"X22 a backslash inside quotes takes the next byte", FRAMING, XFO("\"a\\\",DENY\""), NULL, NULL, {A}, .want = OK},
    {"X22 an escaped quote does not close it", FRAMING, XFO("\"a\\\",DENY"), NULL, NULL, {A}, .want = OK},
    {"X23 an open quote runs into the next line", FRAMING, XFO("\"abc") XFO("DENY"), NULL, NULL, {A}, .want = OK},
    {"X23 the lines are joined in order", FRAMING, XFO("DENY") XFO("\"abc"), NULL, NULL, {A}, .want = CONFLICT},
    {"X24 the name in lowercase", FRAMING, "x-frame-options: DENY\r\n", NULL, NULL, {A}, .want = DENY},
    {"X24 the name in uppercase", FRAMING, "X-FRAME-OPTIONS: DENY\r\n", NULL, NULL, {A}, .want = DENY},
    {"X24 a shorter name is another header", FRAMING, "X-Frame-Option: DENY\r\n", NULL, NULL, {A}, .want = OK},
    {"X24 a longer name is another header", FRAMING, "X-Frame-Options2: DENY\r\n", NULL, NULL, {A}, .want = OK},
    {"X24 the lines of another name between", FRAMING, XFO("SAMEORIGIN") "Vary: x\r\n" XFO("DENY"), NULL, NULL, {A}, .want = CONFLICT},
    {"X25 bytes over 0x7f never fold", FRAMING, XFO("DENY\xC3\xA9"), NULL, NULL, {A}, .want = OK},
    {"X25 a dotted capital I is not i", FRAMING, XFO("SAMEOR\xC4\xB0GIN"), NULL, NULL, {B}, .want = OK},
    {"X26 frame-ancestors overrides DENY", FRAMING, XFO("DENY") FA("*"), NULL, NULL, {B}, .want = OK},
    {"X26 frame-ancestors after it overrides too", FRAMING, FA("*") XFO("DENY"), NULL, NULL, {B}, .want = OK},
    {"X27 a report-only frame-ancestors does not", FRAMING, XFO("DENY") RO("frame-ancestors *"), NULL, NULL, {B}, .want = DENY},
    {"X28 a policy without frame-ancestors does not", FRAMING, XFO("DENY") CSP("script-src 'self'"), NULL, NULL, {B}, .want = DENY},
    {"X29 a skipped frame-ancestors does not", FRAMING, XFO("DENY") FA("\xC3\xA9"), NULL, NULL, {B}, .want = DENY},
    {"X30 no chain: not a child", FRAMING, XFO("DENY"), NULL, NULL, {NULL}, .want = OK},
    {"X30 no chain, under frame-ancestors", FRAMING, FA("'none'"), "Content-Security-Policy\r\n", NULL, {NULL}, .want = OK},

    // C: parsing Content-Security-Policy. CSP § 2.2.1, § 2.2.2, § 3.1.
    {"C1 no policy, nothing said", FRAMING, CSP("default-src 'none'"), NULL, NULL, {B}, .want = OK},
    {"C2 'none'", FRAMING, FA("'none'"), NULL, NULL, {A}, .want = ANC},
    {"C3 'NONE' without case", FRAMING, FA("'NONE'"), NULL, NULL, {A}, .want = ANC},
    {"C4 the directive name in uppercase", FRAMING, CSP("FRAME-ANCESTORS 'self'"), NULL, NULL, {B}, .want = ANC},
    {"C4 the directive name in uppercase allows", FRAMING, CSP("FRAME-ANCESTORS 'self'"), NULL, NULL, {A}, .want = OK},
    {"C4 the directive name in mixed case", FRAMING, CSP("Frame-Ancestors 'none'"), NULL, NULL, {A}, .want = ANC},
    {"C4 a longer name is another directive", FRAMING, CSP("frame-ancestorsx 'none'"), NULL, NULL, {A}, .want = OK},
    {"C5 the first of two directives counts", FRAMING, CSP("frame-ancestors *; frame-ancestors 'none'"), NULL, NULL, {B}, .want = OK},
    {"C5 the first of two directives refuses", FRAMING, CSP("frame-ancestors 'none'; frame-ancestors *"), NULL, NULL, {B}, .want = ANC},
    {"C6 a non-ASCII first is skipped before the duplicate test", FRAMING, CSP("frame-ancestors \xC3\xA9; frame-ancestors 'none'"), NULL, NULL, {B}, .want = ANC},
    {"C7 empty directives and whitespace", FRAMING, CSP("; ;  frame-ancestors 'self' ;"), NULL, NULL, {B}, .want = ANC},
    {"C7 empty directives and whitespace allow", FRAMING, CSP("; ;  frame-ancestors 'self' ;"), NULL, NULL, {A}, .want = OK},
    {"C8 no value: an empty list", FRAMING, CSP("frame-ancestors"), NULL, NULL, {A}, .want = ANC},
    {"C8 no value still hides X-Frame-Options", FRAMING, CSP("frame-ancestors") XFO("ALLOWALL"), NULL, NULL, {A}, .want = ANC},
    {"C8 a value of whitespace", FRAMING, CSP("frame-ancestors \t "), NULL, NULL, {A}, .want = ANC},
    {"C9 two policies on one line, both enforced", FRAMING, CSP("frame-ancestors *, frame-ancestors 'none'"), NULL, NULL, {B}, .want = ANC},
    {"C9 two policies on one line, both allow", FRAMING, CSP("frame-ancestors *, frame-ancestors https:"), NULL, NULL, {B}, .want = OK},
    {"C10 two lines, one refuses", FRAMING, FA("*") FA("'none'"), NULL, NULL, {B}, .want = ANC},
    {"C10 two lines, both allow", FRAMING, FA("*") FA("*"), NULL, NULL, {B}, .want = OK},
    {"C11 the policy without the directive says nothing", FRAMING, CSP("script-src 'self'") FA("'none'"), NULL, NULL, {A}, .want = ANC},
    {"C12 report-only alone", FRAMING, RO("frame-ancestors 'none'"), NULL, NULL, {A}, .want = OK},
    {"C13 the name in lowercase", FRAMING, "content-security-policy: frame-ancestors 'none'\r\n", NULL, NULL, {A}, .want = ANC},
    {"C13 report-only is not enforced by its prefix", FRAMING, "content-security-policy-report-only: frame-ancestors 'none'\r\n", NULL, NULL, {A}, .want = OK},
    {"C14 a bad directive costs only itself", FRAMING, CSP("script-src 'nonce-\xC3\xA9'; frame-ancestors 'none'"), NULL, NULL, {A}, .want = ANC},
    {"C14 a bad policy costs only itself", FRAMING, CSP("script-src \xC3\xA9, frame-ancestors 'none'"), NULL, NULL, {A}, .want = ANC},
    {"C15 every ASCII whitespace separates", FRAMING, CSP("frame-ancestors\t'none'\x0c" "https://b.test"), NULL, NULL, {B}, .want = OK},
    {"C15 a form feed after the name", FRAMING, CSP("frame-ancestors\x0chttps://c.test"), NULL, NULL, {B}, .want = ANC},
    {"C16 empty policies", FRAMING, CSP(", ,") XFO("DENY"), NULL, NULL, {B}, .want = DENY},
    {"C16 an empty value", FRAMING, CSP(""), NULL, NULL, {B}, .want = OK},

    // S: matching a frame-ancestors source list against the chain. CSP
    // § 6.4.2.1 and § 6.7.2.7 to § 6.7.2.12. The frame is https://a.test/
    // unless the row names another.
    {"S1 * matches https", FRAMING, FA("*"), NULL, NULL, {B}, .want = OK},
    {"S1 * matches http", FRAMING, FA("*"), NULL, NULL, {"http://b.test/"}, .want = OK},
    {"S1 * matches an IP address", FRAMING, FA("*"), NULL, NULL, {"http://10.0.2.2:8000/"}, .want = OK},
    {"S2 * matches no opaque ancestor", FRAMING, FA("*"), NULL, NULL, {"opq"}, .want = ANC},
    {"S2 * matches self's scheme", FRAMING, FA("*"), NULL, "ws://a.test/", {"ws://b.test/"}, .want = OK},
    {"S2 * matches no other scheme", FRAMING, FA("*"), NULL, NULL, {"ws://b.test/"}, .want = ANC},
    {"S3 'self', the same origin", FRAMING, FA("'self'"), NULL, NULL, {A}, .want = OK},
    {"S4 'self' upgrades http to https", FRAMING, FA("'self'"), NULL, "http://a.test/", {A}, .want = OK},
    {"S4 'self' upgrades http to wss", FRAMING, FA("'self'"), NULL, "http://a.test/", {"wss://a.test/"}, .want = OK},
    {"S4 'self' allows http to ws", FRAMING, FA("'self'"), NULL, "http://a.test/", {"ws://a.test/"}, .want = OK},
    {"S5 'self' does not downgrade", FRAMING, FA("'self'"), NULL, NULL, {"http://a.test/"}, .want = ANC},
    {"S5 'self' another host", FRAMING, FA("'self'"), NULL, NULL, {B}, .want = ANC},
    {"S6 'self' upgrades on the same port", FRAMING, FA("'self'"), NULL, "http://a.test:8080/", {"https://a.test:8080/"}, .want = OK},
    {"S7 'self' ports neither same nor both default", FRAMING, FA("'self'"), NULL, "http://a.test:8080/", {A}, .want = ANC},
    {"S7 'self' a written port is not the default", FRAMING, FA("'self'"), NULL, "http://a.test:443/", {A}, .want = ANC},
    {"S8 'self' and an opaque ancestor", FRAMING, FA("'self'"), NULL, NULL, {"opq"}, .want = ANC},
    {"S8 'self', the frame and its ancestor one opaque origin", FRAMING, FA("'self'"), NULL, "opq-same", {"opq-same"}, .want = ANC},
    {"S8 'SELF' without case", FRAMING, FA("'SELF'"), NULL, NULL, {A}, .want = OK},
    {"S9 https:", FRAMING, FA("https:"), NULL, NULL, {B}, .want = OK},
    {"S9 HTTPS: without case", FRAMING, FA("HTTPS:"), NULL, NULL, {B}, .want = OK},
    {"S9 http: upgrades", FRAMING, FA("http:"), NULL, NULL, {B}, .want = OK},
    {"S9 wss: matches https", FRAMING, FA("wss:"), NULL, NULL, {B}, .want = OK},
    {"S9 ws: matches https", FRAMING, FA("ws:"), NULL, NULL, {B}, .want = OK},
    {"S9 ws: matches http", FRAMING, FA("ws:"), NULL, NULL, {"http://b.test/"}, .want = OK},
    {"S10 https: does not match http", FRAMING, FA("https:"), NULL, NULL, {"http://b.test/"}, .want = ANC},
    {"S10 wss: does not match http", FRAMING, FA("wss:"), NULL, NULL, {"http://b.test/"}, .want = ANC},
    {"S11 data:", FRAMING, FA("data:"), NULL, NULL, {B}, .want = ANC},
    {"S11 blob:", FRAMING, FA("blob:"), NULL, NULL, {B}, .want = ANC},
    {"S12 no scheme, self's", FRAMING, FA("b.test"), NULL, NULL, {B}, .want = OK},
    {"S12 no scheme, self https does not match http", FRAMING, FA("b.test"), NULL, NULL, {"http://b.test/"}, .want = ANC},
    {"S13 no scheme, self http upgrades", FRAMING, FA("b.test"), NULL, "http://a.test/", {B}, .want = OK},
    {"S13 no scheme, self http matches http", FRAMING, FA("b.test"), NULL, "http://a.test/", {"http://b.test/"}, .want = OK},
    {"S14 https://b.test", FRAMING, FA("https://b.test"), NULL, NULL, {B}, .want = OK},
    {"S14 http://b.test upgrades", FRAMING, FA("http://b.test"), NULL, NULL, {B}, .want = OK},
    {"S14 HTTPS://B.TEST without case", FRAMING, FA("HTTPS://B.TEST"), NULL, NULL, {B}, .want = OK},
    {"S15 https://b.test does not downgrade", FRAMING, FA("https://b.test"), NULL, NULL, {"http://b.test/"}, .want = ANC},
    {"S16 no port, another port", FRAMING, FA("b.test"), NULL, NULL, {"https://b.test:8443/"}, .want = ANC},
    {"S17 the port", FRAMING, FA("b.test:8443"), NULL, NULL, {"https://b.test:8443/"}, .want = OK},
    {"S17 the port, another", FRAMING, FA("b.test:8443"), NULL, NULL, {"https://b.test:8444/"}, .want = ANC},
    {"S17 port *", FRAMING, FA("b.test:*"), NULL, NULL, {"https://b.test:8443/"}, .want = OK},
    {"S17 the default port", FRAMING, FA("b.test:443"), NULL, NULL, {B}, .want = OK},
    {"S17 leading zeros are decimal", FRAMING, FA("b.test:0443"), NULL, NULL, {B}, .want = OK},
    {"S18 80 is not https's default", FRAMING, FA("http://b.test:80"), NULL, NULL, {B}, .want = ANC},
    {"S18 80 without a scheme", FRAMING, FA("b.test:80"), NULL, NULL, {B}, .want = ANC},
    {"S19 a port past 65535", FRAMING, FA("b.test:99999"), NULL, NULL, {B}, .want = ANC},
    {"S19 a port of many digits", FRAMING, FA("b.test:0000000000000000000000443"), NULL, NULL, {B}, .want = OK},
    {"S19 a port 65536 past the one it would wrap to", FRAMING, FA("b.test:65979"), NULL, NULL, {B}, .want = ANC},
    {"S20 *.b.test, a subdomain", FRAMING, FA("*.b.test"), NULL, NULL, {"https://c.b.test/"}, .want = OK},
    {"S20 *.b.test, a deeper subdomain", FRAMING, FA("*.b.test"), NULL, NULL, {"https://d.c.b.test/"}, .want = OK},
    {"S21 *.b.test, not the apex", FRAMING, FA("*.b.test"), NULL, NULL, {B}, .want = ANC},
    {"S21 *.b.test, not a suffix without its dot", FRAMING, FA("*.b.test"), NULL, NULL, {"https://xb.test/"}, .want = ANC},
    {"S22 *.B.TEST without case", FRAMING, FA("*.B.TEST"), NULL, NULL, {"https://c.b.test/"}, .want = OK},
    {"S22 B.TEST without case", FRAMING, FA("B.TEST"), NULL, NULL, {B}, .want = OK},
    {"S23 https://*", FRAMING, FA("https://*"), NULL, NULL, {B}, .want = OK},
    {"S23 https://* and a port", FRAMING, FA("https://*"), NULL, NULL, {"https://b.test:8443/"}, .want = ANC},
    {"S24 an IP host source matches its address", FRAMING, FA("127.0.0.1:8443"), NULL, NULL, {"https://127.0.0.1:8443/"}, .want = OK},
    {"S24 an IP host source with a scheme", FRAMING, FA("http://10.0.2.2:8000"), NULL, "http://10.0.2.2:8000/", {"http://10.0.2.2:8000/"}, .want = OK},
    {"S24 an IP host source keeps the port rule", FRAMING, FA("127.0.0.1"), NULL, NULL, {"https://127.0.0.1:8443/"}, .want = ANC},
    {"S24 an IP host source keeps the scheme rule", FRAMING, FA("127.0.0.1:8000"), NULL, NULL, {"http://127.0.0.1:8000/"}, .want = ANC},
    {"S24 another address", FRAMING, FA("127.0.0.2:8443"), NULL, NULL, {"https://127.0.0.1:8443/"}, .want = ANC},
    {"S24 * as the whole host matches an address", FRAMING, FA("https://*:*"), NULL, NULL, {"https://127.0.0.1:8443/"}, .want = OK},
    {"S24 https://* matches an address on its default port", FRAMING, FA("https://*"), NULL, NULL, {"https://10.0.2.2/"}, .want = OK},
    {"S24 http://*:8080 matches an address on that port", FRAMING, FA("http://*:8080"), NULL, "http://a.test/", {"http://10.0.2.2:8080/"}, .want = OK},
    {"S24 * as the whole host keeps the port rule", FRAMING, FA("https://*"), NULL, NULL, {"https://127.0.0.1:8443/"}, .want = ANC},
    {"S24 no wildcard inside an address", FRAMING, FA("*.0.0.1:8443"), NULL, NULL, {"https://127.0.0.1:8443/"}, .want = ANC},
    {"S24 no wildcard suffix of an address", FRAMING, FA("https://*.1"), NULL, NULL, {"https://127.0.0.1/"}, .want = ANC},
    {"S24 a name is not an address", FRAMING, FA("b.test"), NULL, NULL, {"https://127.0.0.1/"}, .want = ANC},
    {"S25 the path /", FRAMING, FA("https://b.test/"), NULL, NULL, {B}, .want = OK},
    {"S25 the path / after a port", FRAMING, FA("b.test:443/"), NULL, NULL, {B}, .want = OK},
    {"S26 a file path", FRAMING, FA("https://b.test/embed"), NULL, NULL, {B}, .want = ANC},
    {"S26 a directory path", FRAMING, FA("https://b.test/embed/"), NULL, NULL, {B}, .want = ANC},
    {"S26 two slashes", FRAMING, FA("https://b.test//"), NULL, NULL, {B}, .want = ANC},
    {"S27 a trailing dot", FRAMING, FA("b.test."), NULL, NULL, {B}, .want = ANC},
    {"S28 *b.test", FRAMING, FA("*b.test"), NULL, NULL, {B}, .want = ANC},
    {"S28 b..test", FRAMING, FA("b..test"), NULL, NULL, {B}, .want = ANC},
    {"S28 b..test, not even the host b..test", FRAMING, FA("b..test"), NULL, NULL, {"https://b..test/"}, .want = ANC},
    {"S28 the host b..test is a host a wildcard matches", FRAMING, FA("*.test"), NULL, NULL, {"https://b..test/"}, .want = OK},
    {"S28 .b.test", FRAMING, FA(".b.test"), NULL, NULL, {B}, .want = ANC},
    {"S28 https:// alone", FRAMING, FA("https://"), NULL, NULL, {B}, .want = ANC},
    {"S28 ://b.test", FRAMING, FA("://b.test"), NULL, NULL, {B}, .want = ANC},
    {"S28 b.test: is a scheme source", FRAMING, FA("b.test:"), NULL, NULL, {B}, .want = ANC},
    {"S28 b.test:x", FRAMING, FA("b.test:x"), NULL, NULL, {B}, .want = ANC},
    {"S28 b.test:8*", FRAMING, FA("b.test:8*"), NULL, NULL, {B}, .want = ANC},
    {"S28 b.test:43= is no port", FRAMING, FA("b.test:43="), NULL, NULL, {B}, .want = ANC},
    {"S28 1b:", FRAMING, FA("1b:"), NULL, "https://1b/", {"https://1b/"}, .want = ANC},
    {"S28 b_c.test", FRAMING, FA("b_c.test"), NULL, NULL, {"https://b_c.test/"}, .want = ANC},
    {"S28 a wildcard matches b_c.test", FRAMING, FA("*.test"), NULL, NULL, {"https://b_c.test/"}, .want = OK},
    {"S28 'unsafe-inline'", FRAMING, FA("'unsafe-inline'"), NULL, NULL, {A}, .want = ANC},
    {"S28 a nonce", FRAMING, FA("'nonce-abc'"), NULL, NULL, {A}, .want = ANC},
    {"S28 a hash", FRAMING, FA("'sha256-abc='"), NULL, NULL, {A}, .want = ANC},
    {"S28 'self without its quote", FRAMING, FA("'self"), NULL, NULL, {A}, .want = ANC},
    {"S28 b.test with a query", FRAMING, FA("b.test/?x"), NULL, NULL, {B}, .want = ANC},
    {"S29 'none' beside another expression", FRAMING, FA("'none' https://b.test"), NULL, NULL, {B}, .want = OK},
    {"S29 'none' twice", FRAMING, FA("'none' 'none'"), NULL, NULL, {B}, .want = ANC},
    {"S30 every document of the chain", FRAMING, FA("https://a.test"), NULL, NULL, {A, B}, .want = ANC},
    {"S30 every document, each by some expression", FRAMING, FA("'self' https://b.test"), NULL, NULL, {B, A}, .want = OK},
    {"S31 an opaque middle matches nothing", FRAMING, FA("*"), NULL, NULL, {A, "opq", A}, .want = ANC},
    {"S32 a chain of eight", FRAMING, FA("'self' *.b.test"), NULL, NULL,
     {A, "https://c.b.test/", A, "https://d.b.test/", A, A, A, "https://e.b.test/"}, .want = OK},

    // M: mixed content. Mixed Content § 3.2, § 4.3, § 4.4.
    {"M1 http under https", MIXED, .chain = {A}, .url = "http://b.test/", .want = WAY_FRAME_MIXED},
    {"M2 http under http", MIXED, .chain = {"http://a.test/"}, .url = "http://b.test/", .want = OK},
    {"M3 http under an https top", MIXED, .chain = {"http://a.test/", A}, .url = "http://b.test/", .want = WAY_FRAME_MIXED},
    {"M4 http under an opaque parent and an https top", MIXED, .chain = {"opq", A}, .url = "http://b.test/", .want = WAY_FRAME_MIXED},
    {"M5 http under an https middle", MIXED, .chain = {"opq", "https://c.test/", "http://a.test/"}, .url = "http://b.test/", .want = WAY_FRAME_MIXED},
    {"M6 https under https", MIXED, .chain = {A}, .url = "https://b.test/", .want = OK},
    {"M7 loopback http is trustworthy", MIXED, .chain = {A}, .url = "http://127.0.0.1:8000/", .want = OK},
    {"M8 data:", MIXED, .chain = {A}, .url = "data:text/html,x", .want = OK},
    {"M8 about:blank", MIXED, .chain = {A}, .url = "about:blank", .want = OK},
    {"M9 a loopback http document does not prohibit", MIXED, .chain = {"http://127.0.0.1:8000/"}, .url = "http://b.test/", .want = OK},
    {"M10 no chain: a top-level navigation", MIXED, .chain = {NULL}, .url = "http://b.test/", .want = OK},
    {"M11 no address under https", MIXED, .chain = {A}, .url = "not a url", .want = WAY_FRAME_MIXED},
    {"M11 an address os64 refuses, under https", MIXED, .chain = {A}, .url = "http://[::1]/", .want = WAY_FRAME_MIXED},
    {"M11 no address under http", MIXED, .chain = {"http://a.test/"}, .url = "not a url", .want = OK},
    {"M13 http under an opaque top made for https", MIXED, .chain = {"opq"}, .url = "http://b.test/", .prohibited = true, .want = WAY_FRAME_MIXED},
    {"M13 https under an opaque top made for https", MIXED, .chain = {"opq"}, .url = "https://b.test/", .prohibited = true, .want = OK},
    {"M13 loopback http under it", MIXED, .chain = {"opq"}, .url = "http://127.0.0.1:8000/", .prohibited = true, .want = OK},
    {"M13 http under an opaque top, not said", MIXED, .chain = {"opq"}, .url = "http://b.test/", .want = OK},
    {"M13 said with no chain: a top-level navigation", MIXED, .chain = {NULL}, .url = "http://b.test/", .prohibited = true, .want = OK},

    // B: the bounds. IFRAME.md § The Page tree, Load.
    {"B1 depth 1", BOUNDS, .depth = 1, .frames = 0, .want = OK},
    {"B1 depth 8", BOUNDS, .depth = 8, .frames = 0, .want = OK},
    {"B2 depth 9", BOUNDS, .depth = 9, .frames = 0, .want = WAY_FRAME_TOO_DEEP},
    {"B3 the 64th frame", BOUNDS, .depth = 1, .frames = 63, .want = OK},
    {"B4 the 65th frame", BOUNDS, .depth = 1, .frames = 64, .want = WAY_FRAME_TOO_MANY},
    {"B4 far past it", BOUNDS, .depth = 1, .frames = 1000, .want = WAY_FRAME_TOO_MANY},
    {"B5 depth before count", BOUNDS, .depth = 9, .frames = 64, .want = WAY_FRAME_TOO_DEEP},
    {"B6 no frame", BOUNDS, .depth = 0, .frames = 0, .want = OK},
    {"B6 depth 0 is still counted against the tree", BOUNDS, .depth = 0, .frames = 64, .want = WAY_FRAME_TOO_MANY},

    // U: lines too long to read (way_response_t.omitted).
    {"U1 an unread policy", FRAMING, "", "Content-Security-Policy\r\n", NULL, {A}, .want = UNREAD},
    {"U1 an unread policy, the name in lowercase", FRAMING, "", "content-security-policy\r\n", NULL, {A}, .want = UNREAD},
    {"U2 a readable refusal stands", FRAMING, FA("'none'"), "Content-Security-Policy\r\n", NULL, {A}, .want = ANC},
    {"U3 a readable allowance does not", FRAMING, FA("*"), "Content-Security-Policy\r\n", NULL, {A}, .want = UNREAD},
    {"U4 an unread X-Frame-Options", FRAMING, "", "X-Frame-Options\r\n", NULL, {A}, .want = UNREAD},
    {"U4 an unread X-Frame-Options beside ALLOWALL", FRAMING, XFO("ALLOWALL"), "X-Frame-Options\r\n", NULL, {A}, .want = UNREAD},
    {"U4 a readable DENY stands", FRAMING, XFO("DENY"), "X-Frame-Options\r\n", NULL, {A}, .want = DENY},
    {"U5 X-Frame-Options is not read under frame-ancestors", FRAMING, FA("*"), "X-Frame-Options\r\n", NULL, {A}, .want = OK},
    {"U6 an unread report-only line", FRAMING, "", "Content-Security-Policy-Report-Only\r\n", NULL, {A}, .want = OK},
    {"U6 another unread name", FRAMING, XFO("SAMEORIGIN"), "Link\r\nSet-Cookie\r\n", NULL, {A}, .want = OK},
    {"U6 several names, one of them a policy", FRAMING, "", "Link\r\nContent-Security-Policy\r\n", NULL, {A}, .want = UNREAD},
    {"U7 an unread policy beside a readable DENY", FRAMING, XFO("DENY"), "Content-Security-Policy\r\n", NULL, {A}, .want = UNREAD},
    // A block the walk cannot finish: what follows the line it stops at is
    // unread, as an omitted policy line is.
    {"U8 no space after a colon, before DENY", FRAMING, "Foo:bar\r\n" XFO("DENY"), NULL, NULL, {A}, .want = UNREAD},
    {"U8 no space after a colon, before frame-ancestors", FRAMING, "Foo:bar\r\n" FA("'none'"), NULL, NULL, {A}, .want = UNREAD},
    {"U8 a last line without its CRLF", FRAMING, "Content-Security-Policy: frame-ancestors 'none'", NULL, NULL, {A}, .want = UNREAD},
    {"U8 a frame-ancestors refusal read before the bad line stands", FRAMING, FA("'none'") "Foo:bar\r\n", NULL, NULL, {A}, .want = ANC},
    {"U8 an allowance read before the bad line does not", FRAMING, FA("*") "Foo:bar\r\n", NULL, NULL, {B}, .want = UNREAD},
    {"U8 a well-formed block that allows", FRAMING, FA("*") "Foo: bar\r\n", NULL, NULL, {B}, .want = OK},

    // N: the address, before any fetch (HTML § 4.8.5's shared attribute
    // processing steps, and the browser's own schemes).
    {"N1 nothing to resolve", ADDRESS, .chain = {A}, .url = "", .want = WAY_FRAME_BLANK},
    {"N1 no address at all", ADDRESS, .chain = {A}, .url = NULL, .want = WAY_FRAME_BLANK},
    {"N2 about:blank", ADDRESS, .chain = {A}, .url = "about:blank", .want = WAY_FRAME_BLANK},
    {"N2 about:blank with a fragment", ADDRESS, .chain = {A}, .url = "about:blank#top", .want = WAY_FRAME_BLANK},
    {"N2 about:blank with a query", ADDRESS, .chain = {A}, .url = "about:blank?x", .want = WAY_FRAME_BLANK},
    {"N2 the scheme in any case", ADDRESS, .chain = {A}, .url = "ABOUT:blank", .want = WAY_FRAME_BLANK},
    {"N2 a longer path is not blank", ADDRESS, .chain = {A}, .url = "about:blanket", .want = WAY_FRAME_UNSUPPORTED},
    {"N2 the path's case counts", ADDRESS, .chain = {A}, .url = "about:BLANK", .want = WAY_FRAME_UNSUPPORTED},
    {"N2 about:srcdoc by address", ADDRESS, .chain = {A}, .url = "about:srcdoc", .want = WAY_FRAME_SRCDOC},
    {"N2 about:srcdoc with a query", ADDRESS, .chain = {A}, .url = "about:srcdoc?q", .want = WAY_FRAME_SRCDOC},
    {"N2 about:srcdoc with a fragment", ADDRESS, .chain = {A}, .url = "about:srcdoc#z", .want = WAY_FRAME_SRCDOC},
    {"N2 about:srcdoc, the scheme in any case", ADDRESS, .chain = {A}, .url = "About:srcdoc",
     .want = WAY_FRAME_SRCDOC},
    {"N2 a longer path is not srcdoc", ADDRESS, .chain = {A}, .url = "about:srcdocx", .want = WAY_FRAME_UNSUPPORTED},
    {"N2 a shorter path is not srcdoc", ADDRESS, .chain = {A}, .url = "about:srcdo", .want = WAY_FRAME_UNSUPPORTED},
    {"N2 the srcdoc path's case counts", ADDRESS, .chain = {A}, .url = "about:SRCDOC", .want = WAY_FRAME_UNSUPPORTED},
    {"N2 about:srcdoc in a srcdoc document does not recurse", ADDRESS, .chain = {"about:srcdoc", A},
     .url = "about:srcdoc", .want = WAY_FRAME_SRCDOC, .origins = {A}},
    {"N2 about:srcdoc in a srcdoc document, its fragment", ADDRESS, .chain = {"about:srcdoc#x", A},
     .url = "about:srcdoc#x", .want = WAY_FRAME_SRCDOC, .origins = {A}},
    {"N2 about:blank in about:blank does not recurse", ADDRESS, .chain = {"about:blank", A}, .url = "about:blank",
     .want = WAY_FRAME_BLANK, .origins = {A}},
    {"N3 the page itself (src=\"#\")", ADDRESS, .chain = {"https://a.test/p"}, .url = "https://a.test/p#",
     .want = WAY_FRAME_RECURSION},
    {"N3 the page itself, its own fragment", ADDRESS, .chain = {"https://a.test/p#x"}, .url = "https://a.test/p",
     .want = WAY_FRAME_RECURSION},
    {"N3 the top-level page from a frame", ADDRESS, .chain = {"https://b.test/f", "https://a.test/p"},
     .url = "https://a.test/p#y", .want = WAY_FRAME_RECURSION},
    {"N3 an empty query on a page that has one is the page itself", ADDRESS, .chain = {"https://a.test/p?"},
     .url = "https://a.test/p?", .want = WAY_FRAME_RECURSION},
    {"N3 src=\"?\" on a page with no query is another address", ADDRESS, .chain = {"https://a.test/p"},
     .url = "https://a.test/p?", .want = OK},
    {"N3 another query is another address", ADDRESS, .chain = {"https://a.test/p?a=1"}, .url = "https://a.test/p?a=2",
     .want = OK},
    {"N3 the default https port spelled", ADDRESS, .chain = {"https://a.test/p"}, .url = "https://a.test:443/p",
     .want = WAY_FRAME_RECURSION},
    {"N3 the default https port spelled by the page", ADDRESS, .chain = {"https://a.test:443/p"},
     .url = "https://a.test/p#x", .want = WAY_FRAME_RECURSION},
    {"N3 the default http port spelled", ADDRESS, .chain = {"http://a.test/p"}, .url = "http://a.test:80/p",
     .want = WAY_FRAME_RECURSION},
    {"N3 the host in capitals", ADDRESS, .chain = {"https://a.test/p"}, .url = "https://A.TEST/p",
     .want = WAY_FRAME_RECURSION},
    {"N3 another port is another address", ADDRESS, .chain = {"https://a.test/p"}, .url = "https://a.test:8443/p",
     .want = OK},
    {"N3 http's port under https is another address", ADDRESS, .chain = {"https://a.test/p"},
     .url = "https://a.test:80/p", .want = OK},
    {"N3 another scheme is another address", ADDRESS, .chain = {"http://a.test/p"}, .url = "https://a.test/p",
     .want = OK},
    {"N3 another host is another address", ADDRESS, .chain = {"https://a.test/p"}, .url = "https://b.test/p",
     .want = OK},
    {"N3 http on https's port is another address", ADDRESS, .chain = {"https://a.test/p"},
     .url = "http://a.test:443/p", .want = OK},
    {"N3 the path's case counts", ADDRESS, .chain = {"https://a.test/p"}, .url = "https://a.test/P", .want = OK},
    {"N3 an empty path is the root", ADDRESS, .chain = {"https://a.test/"}, .url = "https://a.test",
     .want = WAY_FRAME_RECURSION},
    {"N3 another path", ADDRESS, .chain = {"https://a.test/p"}, .url = "https://a.test/q", .want = OK},
    {"N3 the start of the page's address", ADDRESS, .chain = {"https://a.test/p/q"}, .url = "https://a.test/p/",
     .want = OK},
    {"N4 javascript:", ADDRESS, .chain = {A}, .url = "javascript:alert(1)", .want = WAY_FRAME_JAVASCRIPT},
    {"N4 javascript: in any case", ADDRESS, .chain = {A}, .url = "JavaScript:void(0)", .want = WAY_FRAME_JAVASCRIPT},
    {"N5 a file under a web page", ADDRESS, .chain = {A}, .url = "file:///etc/hosts", .want = WAY_FRAME_LOCAL_REFUSED},
    {"N5 a file under http", ADDRESS, .chain = {"http://a.test/"}, .url = "file:///x", .want = WAY_FRAME_LOCAL_REFUSED},
    {"N5 a file under a local frame of a web page", ADDRESS, .chain = {"file:///a.html", A}, .url = "file:///x",
     .want = WAY_FRAME_LOCAL_REFUSED},
    {"N5 a file under about:blank holding a web page's origin", ADDRESS, .chain = {"about:blank"},
     .url = "file:///x", .want = WAY_FRAME_LOCAL_REFUSED, .origins = {A}},
    {"N5 a file under a web page whose origin is opaque (sandboxed)", ADDRESS, .chain = {"https://a.test/s"},
     .url = "file:///x", .want = WAY_FRAME_LOCAL_REFUSED, .origins = {"data:text/html,x"}},
    {"N5 a file under a local page's about:blank", ADDRESS, .chain = {"about:blank", "file:///a.html"},
     .url = "file:///x", .want = WAY_FRAME_LOCAL, .origins = {"file:///a.html"}},
    {"N5 a file under a local page's srcdoc", ADDRESS, .chain = {"about:srcdoc", "file:///a.html"},
     .url = "file:///x", .want = WAY_FRAME_LOCAL, .origins = {"file:///a.html"}},
    {"N5 a file under a local page's data: frame", ADDRESS, .chain = {"data:text/html,x", "file:///a.html"},
     .url = "file:///x", .want = WAY_FRAME_LOCAL_REFUSED},
    {"N5 a file under a local page's sandboxed frame of a file", ADDRESS, .chain = {"file:///b.html", "file:///a.html"},
     .url = "file:///x", .want = WAY_FRAME_LOCAL_REFUSED, .origins = {"opq"}},
    {"N5 a file under a file two down a sandboxed one", ADDRESS, .chain = {"file:///c.html", "file:///b.html"},
     .url = "file:///x", .want = WAY_FRAME_LOCAL_REFUSED, .origins = {NULL, "opq"}},
    {"N5 a file under a local address holding a web origin", ADDRESS, .chain = {"file:///a.html"},
     .url = "file:///x", .want = WAY_FRAME_LOCAL_REFUSED, .origins = {A}},
    {"N5 a file in a local page", ADDRESS, .chain = {"file:///tests/pages/a.html"}, .url = "file:///tests/pages/b.html",
     .want = WAY_FRAME_LOCAL},
    {"N5 a file two local pages down", ADDRESS, .chain = {"file:///b.html", "file:///a.html"}, .url = "file:///c.html",
     .want = WAY_FRAME_LOCAL},
    {"N5 the start of a local page's address is another file", ADDRESS, .chain = {"file:///a.html"},
     .url = "file:///a.h", .want = WAY_FRAME_LOCAL},
    {"N5 a local page framing itself", ADDRESS, .chain = {"file:///a.html"}, .url = "file:///a.html#x",
     .want = WAY_FRAME_RECURSION},
    {"N6 https", ADDRESS, .chain = {A}, .url = "https://b.test/f", .want = OK},
    {"N6 http (mixed is judged at the hop)", ADDRESS, .chain = {A}, .url = "http://b.test/f", .want = OK},
    {"N6 http from a local page", ADDRESS, .chain = {"file:///a.html"}, .url = "http://b.test/", .want = OK},
    {"N7 data:", ADDRESS, .chain = {A}, .url = "data:text/html,<p>x", .want = WAY_FRAME_DATA},
    {"N7 data: in any case", ADDRESS, .chain = {A}, .url = "DATA:text/plain,x", .want = WAY_FRAME_DATA},
    {"N7 data: under http", ADDRESS, .chain = {"http://a.test/"}, .url = "data:,x", .want = WAY_FRAME_DATA},
    {"N7 data: under a local page", ADDRESS, .chain = {"file:///a.html"}, .url = "data:,x", .want = WAY_FRAME_DATA},
    {"N7 data: under an opaque (sandboxed) document", ADDRESS, .chain = {"https://a.test/s"}, .url = "data:,x",
     .want = WAY_FRAME_DATA, .origins = {"data:text/html,x"}},
    {"N7 data: under a data: document", ADDRESS, .chain = {"data:text/html,a", A}, .url = "data:,x",
     .want = WAY_FRAME_DATA},
    {"N7 data: equal to its parent's address", ADDRESS, .chain = {"data:text/html,a", A}, .url = "data:text/html,a",
     .want = WAY_FRAME_RECURSION},
    {"N7 blob:", ADDRESS, .chain = {A}, .url = "blob:https://a.test/0f6e", .want = WAY_FRAME_BLOB},
    {"N7 blob: in any case", ADDRESS, .chain = {A}, .url = "Blob:https://a.test/0f6e", .want = WAY_FRAME_BLOB},
    {"N7 blob: of another origin (the take judges it)", ADDRESS, .chain = {A}, .url = "blob:https://b.test/1",
     .want = WAY_FRAME_BLOB},
    {"N7 blob: under an opaque (sandboxed) document", ADDRESS, .chain = {"https://a.test/s"},
     .url = "blob:null/0f6e", .want = WAY_FRAME_BLOB, .origins = {"data:text/html,x"}},
    {"N7 blob: equal to its parent's address", ADDRESS, .chain = {"blob:https://a.test/0f6e", A},
     .url = "blob:https://a.test/0f6e#x", .want = WAY_FRAME_RECURSION},
    {"N7 gopher:", ADDRESS, .chain = {A}, .url = "gopher://a.test/1", .want = WAY_FRAME_UNSUPPORTED},
    {"N7 not an address", ADDRESS, .chain = {A}, .url = "no scheme here", .want = WAY_FRAME_UNSUPPORTED},
    {"N8 no chain", ADDRESS, .chain = {NULL}, .url = "file:///x", .want = WAY_FRAME_LOCAL},
};

static way_frame_verdict_t judge(const row_t *row)
{
    way_origin_t ancestors[CHAIN_MAX];
    size_t n = chain(row->chain, ancestors);
    if (row->kind == BOUNDS)
        return way_frame_bounds(row->depth, row->frames);
    if (row->kind == MIXED)
        return way_frame_mixed(row->url, ancestors, n, row->prohibited);
    if (row->kind == ADDRESS) {
        for (size_t i = 0; i < n; i++)
            if (row->origins[i] != NULL)
                origin(row->origins[i], &ancestors[i]);
        size_t before = allocations;
        way_frame_verdict_t got = way_frame_address(row->url, row->chain, ancestors, n);
        expect("the address allocates nothing", allocations == before, row->id);
        return got;
    }
    way_origin_t frame;
    origin(row->frame != NULL ? row->frame : A, &frame);
    // Each block in a buffer of exactly its length, with no terminator to
    // lean on.
    size_t hlen = strlen(row->headers), olen = row->omitted != NULL ? strlen(row->omitted) : 0;
    char *headers = malloc(hlen != 0 ? hlen : 1), *omitted = malloc(olen != 0 ? olen : 1);
    memcpy(headers, row->headers, hlen);
    if (olen != 0)
        memcpy(omitted, row->omitted, olen);
    way_response_t resp = {200, headers, hlen, row->omitted != NULL ? omitted : NULL, olen};
    way_frame_verdict_t got = way_frame_framing(&resp, &frame, ancestors, n);
    free(headers);
    free(omitted);
    return got;
}

static void table(void)
{
    for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++) {
        way_frame_verdict_t got = judge(&kRows[i]);
        char detail[160];
        snprintf(detail, sizeof(detail), "got %s, want %s", way_frame_verdict_name(got),
                 way_frame_verdict_name(kRows[i].want));
        expect(kRows[i].id, got == kRows[i].want, detail);
    }
}

// ── The names ───────────────────────────────────────────────────────────

static void names(void)
{
    const char *seen[32];
    size_t count = 0;
    for (int32_t v = WAY_FRAME_ALLOWED; v <= WAY_FRAME_BLOB; v++) {
        const char *name = way_frame_verdict_name((way_frame_verdict_t)v);
        bool printable = name[0] != '\0';
        for (const char *p = name; *p != '\0'; p++)
            printable = printable && ((*p >= 'a' && *p <= 'z') || *p == '-');
        expect("names: lowercase words and dashes", printable, name);
        for (size_t i = 0; i < count; i++)
            expect("names: each its own", strcmp(seen[i], name) != 0, name);
        seen[count++] = name;
    }
    expect("names: too-many", strcmp(way_frame_verdict_name(WAY_FRAME_TOO_MANY), "too-many") == 0, NULL);
    expect("names: about-srcdoc", strcmp(way_frame_verdict_name(WAY_FRAME_SRCDOC), "about-srcdoc") == 0, NULL);
    expect("names: data-address", strcmp(way_frame_verdict_name(WAY_FRAME_DATA), "data-address") == 0, NULL);
    expect("names: blob-address", strcmp(way_frame_verdict_name(WAY_FRAME_BLOB), "blob-address") == 0, NULL);
    expect("names: unknown", strcmp(way_frame_verdict_name((way_frame_verdict_t)99), "unknown") == 0, NULL);
}

// ── Out of memory ───────────────────────────────────────────────────────

static void out_of_memory(void)
{
    way_origin_t top;
    origin(A, &top);
    fail_at = allocations + 1;
    way_frame_verdict_t got = way_frame_mixed("http://b.test/", &top, 1, false);
    fail_at = 0;
    expect("M12 the parse out of memory refuses", got == WAY_FRAME_MIXED, way_frame_verdict_name(got));
    // Nothing allocates in the judgements that read headers.
    way_origin_t frame;
    origin(A, &frame);
    const char *block = FA("'self' https: *.b.test:443/") XFO("SAMEORIGIN, DENY");
    way_response_t resp = {200, block, strlen(block), "Link\r\n", 6};
    size_t before = allocations;
    fail_at = allocations + 1;
    got = way_frame_framing(&resp, &frame, &top, 1);
    fail_at = 0;
    expect("framing allocates nothing", allocations == before && got == WAY_FRAME_ALLOWED,
           way_frame_verdict_name(got));
}

// ── Fuzz ────────────────────────────────────────────────────────────────

static uint64_t seed = 0x9e3779b97f4a7c15ull;

static uint32_t rnd(uint32_t below)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (uint32_t)(seed % below);
}

static const char *const kNames[] = {
    "X-Frame-Options", "x-frame-options", "X-FRAME-OPTIONS", "Content-Security-Policy",
    "content-security-policy", "Content-Security-Policy-Report-Only", "Vary", "X-Frame-Option",
};

static const char *const kPieces[] = {
    "DENY", "sameorigin", "ALLOWALL", "ALLOW-FROM", "\"", "\\", ",", ";", " ", "\t", "\x0c",
    "frame-ancestors", "FRAME-ANCESTORS", "'self'", "'none'", "*", "https:", "http://", "https://",
    "*.b.test", "b.test", "a.test:443", ":", ":*", "/", "//", "127.0.0.1", "\xC3\xA9", "'", ".",
    "65536", "0443", "ws:", "x",
};

static const char *const kOrigins[] = {A, B, "http://a.test/", "https://c.b.test/", "https://127.0.0.1:8443/",
                                       "opq", "https://a.test:8443/"};

// One header block of random lines, each well formed or not.
static size_t random_block(char *out, size_t cap)
{
    size_t len = 0;
    uint32_t lines = rnd(6);
    for (uint32_t l = 0; l < lines && len + 200 < cap; l++) {
        const char *name = kNames[rnd(sizeof(kNames) / sizeof(kNames[0]))];
        len += (size_t)snprintf(out + len, cap - len, "%s: ", name);
        uint32_t pieces = rnd(12);
        for (uint32_t p = 0; p < pieces && len + 64 < cap; p++) {
            if (rnd(8) == 0) {
                out[len++] = (char)(1 + rnd(255));      // any byte but NUL, CR and LF among them
            } else {
                const char *piece = kPieces[rnd(sizeof(kPieces) / sizeof(kPieces[0]))];
                memcpy(out + len, piece, strlen(piece));
                len += strlen(piece);
            }
        }
        if (rnd(10) != 0) {
            out[len++] = '\r';
            out[len++] = '\n';
        }
    }
    return len;
}

static size_t cut_checks;           // cuts inside a line of a block that refused

static void fuzz(uint32_t rounds)
{
    char block[4096];
    for (uint32_t r = 0; r < rounds; r++) {
        size_t len = random_block(block, sizeof(block));
        size_t cut = rnd((uint32_t)len + 1);            // the block cut anywhere
        char *exact = malloc(cut != 0 ? cut : 1);
        memcpy(exact, block, cut);
        char omitted_text[64];
        size_t olen = rnd(3) == 0 ? (size_t)snprintf(omitted_text, sizeof(omitted_text), "%s\r\n",
                                                      kNames[rnd(sizeof(kNames) / sizeof(kNames[0]))]) : 0;
        size_t ocut = olen != 0 ? rnd((uint32_t)olen + 1) : 0;
        char *omitted = malloc(ocut != 0 ? ocut : 1);
        memcpy(omitted, omitted_text, ocut);
        way_response_t resp = {200, exact, cut, ocut != 0 ? omitted : NULL, ocut};

        way_origin_t frame, ancestors[10];
        origin(kOrigins[rnd(sizeof(kOrigins) / sizeof(kOrigins[0]))], &frame);
        size_t n = rnd(10);
        for (size_t i = 0; i < n; i++)
            origin(kOrigins[rnd(sizeof(kOrigins) / sizeof(kOrigins[0]))], &ancestors[i]);
        way_frame_verdict_t first = way_frame_framing(&resp, &frame, ancestors, n);
        way_frame_verdict_t again = way_frame_framing(&resp, &frame, ancestors, n);
        if (first != again || first > WAY_FRAME_UNREADABLE) {
            expect("fuzz: one answer for one input", false, way_frame_verdict_name(first));
            break;
        }

        // The direction of a cut: a block cut inside a line holds text
        // nobody read, so it never allows what the whole block refused. A
        // cut at a line's end is a whole, shorter block, judged on its own.
        char *whole = malloc(len != 0 ? len : 1);
        memcpy(whole, block, len);
        way_response_t all = {200, whole, len, resp.omitted, resp.omitted_len};
        way_frame_verdict_t entire = way_frame_framing(&all, &frame, ancestors, n);
        bool inside = cut != 0 && !(cut >= 2 && block[cut - 2] == '\r' && block[cut - 1] == '\n');
        if (inside && entire != WAY_FRAME_ALLOWED) {
            cut_checks++;
            if (first == WAY_FRAME_ALLOWED) {
                expect("fuzz: a block cut inside a line allows what the whole refused", false,
                       way_frame_verdict_name(entire));
                free(whole);
                break;
            }
        }
        free(whole);

        // The same bytes as an address for the mixed-content hop, in a
        // buffer of exactly its length and its terminator.
        size_t ulen = cut < 200 ? cut : 200;
        char *url = malloc(ulen + 1);
        memcpy(url, block, ulen);
        url[ulen] = '\0';
        for (size_t i = 0; i < ulen; i++)
            if (url[i] == '\0')
                url[i] = 'x';
        way_frame_verdict_t mixed = way_frame_mixed(url, ancestors, n, rnd(2) != 0);
        if (mixed != WAY_FRAME_ALLOWED && mixed != WAY_FRAME_MIXED)
            expect("fuzz: the hop answers allowed or mixed", false, way_frame_verdict_name(mixed));
        free(url);
        free(exact);
        free(omitted);
    }
    expect("fuzz: some cut inside a line of a refused block was judged", rounds < 100 || cut_checks > 0, NULL);
}

// An address the caller did not give (a NULL one, or no list at all) is
// compared with nothing, and says nothing of a file, which the origins
// decide. The table cannot spell either.
static void addresses_unsaid(void)
{
    way_origin_t up[2];
    origin("opq", &up[0]);      // a sandboxed page's
    origin("file:///a.html", &up[1]);
    const char *const unsaid[2] = {NULL, "file:///a.html"};
    expect("N5 a file under a sandboxed document whose address is not given",
           way_frame_address("file:///x", unsaid, up, 2) == WAY_FRAME_LOCAL_REFUSED, NULL);
    expect("N5 a file with no addresses given, under a sandboxed document",
           way_frame_address("file:///x", NULL, up, 2) == WAY_FRAME_LOCAL_REFUSED, NULL);
    expect("N5 a file with no addresses given, under a local page",
           way_frame_address("file:///x", NULL, up + 1, 1) == WAY_FRAME_LOCAL, NULL);
    expect("N5 a file with no chain and no addresses", way_frame_address("file:///x", NULL, up, 0) == WAY_FRAME_LOCAL,
           NULL);
    expect("N3 an address not given recurses with nothing",
           way_frame_address("https://a.test/p", unsaid, up, 2) == WAY_FRAME_ALLOWED, NULL);
    expect("N3 no addresses given: nothing to recurse with",
           way_frame_address("https://a.test/p", NULL, up, 2) == WAY_FRAME_ALLOWED, NULL);
}

int main(int argc, char **argv)
{
    uint32_t rounds = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : 20000;
    table();
    addresses_unsaid();
    names();
    out_of_memory();
    fuzz(rounds);
    if (failures != 0) {
        fprintf(stderr, "frame policy: %d of %d checks FAILED\n", failures, checks);
        return 1;
    }
    printf("frame policy: all %d checks passed (%zu table rows, %u fuzz rounds, %zu cuts inside a line)\n",
           checks, sizeof(kRows) / sizeof(kRows[0]), rounds, cut_checks);
    return 0;
}
