// test_opener_policy_host.c — libway's opener policy (way/opener_policy.h)
// on the host, under the sanitizers.
//
// Four tables. PARSE: the header's lines and the response's address, each
// row named for the rule it holds (RFC 9651 § 4.2's item, HTML's secure
// context, two lines, an unread line), the rows marked "captured" being
// header values Chrome 159 and Firefox 161 were each seen to read the same
// way, and F15 the one they read differently. INITIAL: the first
// document's policy. CHECK: HTML § 7.1.3.2's steps, a row each, the popup
// variant and the ordinary one. CAPTURE: what Chrome
// 159.0.8154.59 and Firefox 161.0 did, as data: an opener of each policy
// opened a popup to a page of each policy on its own origin and on another
// ("first"), and to a page with no policy that then went to such a page
// ("later"); a row says whether the link was cut (the opener's `w.closed`
// and the popup's `opener === null` agreed in every one of the 64 cases in
// both browsers). Chrome's must equal the check's answer; Firefox's must
// equal it with noopener-allow-popups read as unsafe-none, which is the
// one way the two differ (WINDOW_OPEN.md, WO.4a as built). Then a fuzz loop
// of cut and garbled values, each in a buffer of exactly its own length.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "way/opener_policy.h"

// origin.c links the allocator and a lock that yields; the policy itself
// allocates nothing.
void *os64_malloc(size_t size)
{
    return malloc(size != 0 ? size : 1);
}

void *os64_calloc(size_t count, size_t size)
{
    return calloc(count != 0 ? count : 1, size != 0 ? size : 1);
}

void os64_free(void *ptr)
{
    free(ptr);
}

void os64_yield(void)
{
}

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

#define C_UN WAY_COOP_UNSAFE_NONE
#define C_SOAP WAY_COOP_SAME_ORIGIN_ALLOW_POPUPS
#define C_SO WAY_COOP_SAME_ORIGIN
#define C_NAP WAY_COOP_NOOPENER_ALLOW_POPUPS

// ── Parse ───────────────────────────────────────────────────────────────

typedef struct {
    const char *id;
    const char *block;      // header lines, "Name: value\r\n"
    const char *omitted;    // names not read, or NULL
    const char *url;
    way_coop_t want;
} ParseRow;

static const ParseRow kParse[] = {
    {"P1 each value", "Cross-Origin-Opener-Policy: same-origin\r\n", NULL, "https://a.test/", C_SO},
    {"P1 each value", "Cross-Origin-Opener-Policy: same-origin-allow-popups\r\n", NULL, "https://a.test/", C_SOAP},
    {"P1 each value", "Cross-Origin-Opener-Policy: noopener-allow-popups\r\n", NULL, "https://a.test/", C_NAP},
    {"P1 each value", "Cross-Origin-Opener-Policy: unsafe-none\r\n", NULL, "https://a.test/", C_UN},
    {"P2 no line", "Content-Type: text/html\r\n", NULL, "https://a.test/", C_UN},
    {"P3 the name's case is not", "cross-origin-OPENER-policy: same-origin\r\n", NULL, "https://a.test/", C_SO},
    {"P4 among other lines", "X-A: 1\r\nCross-Origin-Opener-Policy: same-origin\r\nX-B: 2\r\n", NULL,
     "https://a.test/", C_SO},
    // HTML "obtain a cross-origin opener policy" step 2.
    {"S1 not secure", "Cross-Origin-Opener-Policy: same-origin\r\n", NULL, "http://a.test/", C_UN},
    {"S2 loopback http is secure", "Cross-Origin-Opener-Policy: same-origin\r\n", NULL, "http://127.0.0.1:8751/",
     C_SO},
    // way_url_trustworthy's own rule: os64 cannot promise the name resolves
    // to loopback (origin.h).
    {"S4 the name localhost is not", "Cross-Origin-Opener-Policy: same-origin\r\n", NULL, "http://localhost:8752/",
     C_UN},
    {"S3 no address", "Cross-Origin-Opener-Policy: same-origin\r\n", NULL, "", C_UN},
    // RFC 8941 § 4.2, captured.
    {"F1 captured: the value's case is", "Cross-Origin-Opener-Policy: Same-Origin\r\n", NULL, "https://a.test/", C_UN},
    {"F2 captured: a string parameter", "Cross-Origin-Opener-Policy: same-origin; report-to=\"x\"\r\n", NULL,
     "https://a.test/", C_SO},
    {"F3 captured: a bare key", "Cross-Origin-Opener-Policy: same-origin;x\r\n", NULL, "https://a.test/", C_SO},
    {"F4 captured: a boolean", "Cross-Origin-Opener-Policy: same-origin;x=?1\r\n", NULL, "https://a.test/", C_SO},
    {"F5 captured: an uppercase key", "Cross-Origin-Opener-Policy: same-origin;X=1\r\n", NULL, "https://a.test/",
     C_UN},
    {"F6 captured: two lines", "Cross-Origin-Opener-Policy: same-origin\r\nCross-Origin-Opener-Policy: same-origin\r\n",
     NULL, "https://a.test/", C_UN},
    {"F7 captured: a list", "Cross-Origin-Opener-Policy: same-origin, unsafe-none\r\n", NULL, "https://a.test/", C_UN},
    {"F8 captured: a string", "Cross-Origin-Opener-Policy: \"same-origin\"\r\n", NULL, "https://a.test/", C_UN},
    {"F9 captured: an empty key", "Cross-Origin-Opener-Policy: same-origin;\r\n", NULL, "https://a.test/", C_UN},
    {"F10 captured: a space before the semicolon", "Cross-Origin-Opener-Policy: same-origin ;x\r\n", NULL,
     "https://a.test/", C_UN},
    {"F11 captured: empty", "Cross-Origin-Opener-Policy: \r\n", NULL, "https://a.test/", C_UN},
    {"F12 captured: plus-COEP is not the header's", "Cross-Origin-Opener-Policy: same-origin-plus-COEP\r\n", NULL,
     "https://a.test/", C_UN},
    {"F13 captured: a byte sequence", "Cross-Origin-Opener-Policy: same-origin;x=:YQ==:\r\n", NULL, "https://a.test/",
     C_SO},
    {"F14 captured: a decimal", "Cross-Origin-Opener-Policy: same-origin;x=1.5\r\n", NULL, "https://a.test/", C_SO},
    // The one value the two browsers read differently: Firefox 161 takes a
    // Date parameter (RFC 9651, which HTML's structured fields now are) and
    // Chrome 159 refuses it (RFC 8941's items, before Dates). RFC 9651's.
    {"F15 a date parameter, RFC 9651's", "Cross-Origin-Opener-Policy: same-origin;x=@1\r\n", NULL, "https://a.test/",
     C_SO},
    {"F16 a date is an integer", "Cross-Origin-Opener-Policy: same-origin;x=@1.5\r\n", NULL, "https://a.test/", C_UN},
    // RFC 8941 § 4.2's other rules.
    {"R1 spaces around", "Cross-Origin-Opener-Policy:   same-origin  \r\n", NULL, "https://a.test/", C_SO},
    {"R2 spaces after the semicolon", "Cross-Origin-Opener-Policy: same-origin;  a=1;b\r\n", NULL, "https://a.test/",
     C_SO},
    {"R3 another token", "Cross-Origin-Opener-Policy: same-site\r\n", NULL, "https://a.test/", C_UN},
    {"R3 a value's prefix", "Cross-Origin-Opener-Policy: same-orig\r\n", NULL, "https://a.test/", C_UN},
    {"R3 a value and more", "Cross-Origin-Opener-Policy: same-origins\r\n", NULL, "https://a.test/", C_UN},
    {"R4 a token's colon and slash", "Cross-Origin-Opener-Policy: same-origin/x\r\n", NULL, "https://a.test/", C_UN},
    {"R5 an integer", "Cross-Origin-Opener-Policy: 1\r\n", NULL, "https://a.test/", C_UN},
    {"R6 an integer parameter", "Cross-Origin-Opener-Policy: same-origin;x=-123456789012345\r\n", NULL,
     "https://a.test/", C_SO},
    {"R7 sixteen digits", "Cross-Origin-Opener-Policy: same-origin;x=1234567890123456\r\n", NULL, "https://a.test/",
     C_UN},
    {"R8 a decimal of four places", "Cross-Origin-Opener-Policy: same-origin;x=1.2345\r\n", NULL, "https://a.test/",
     C_UN},
    {"R9 a decimal with no places", "Cross-Origin-Opener-Policy: same-origin;x=1.\r\n", NULL, "https://a.test/", C_UN},
    {"R10 thirteen digits before the point", "Cross-Origin-Opener-Policy: same-origin;x=1234567890123.5\r\n", NULL,
     "https://a.test/", C_UN},
    {"R11 twelve digits before the point", "Cross-Origin-Opener-Policy: same-origin;x=123456789012.5\r\n", NULL,
     "https://a.test/", C_SO},
    {"R12 a lone minus", "Cross-Origin-Opener-Policy: same-origin;x=-\r\n", NULL, "https://a.test/", C_UN},
    {"R13 an escaped quote", "Cross-Origin-Opener-Policy: same-origin;x=\"a\\\"b\"\r\n", NULL, "https://a.test/", C_SO},
    {"R14 a bad escape", "Cross-Origin-Opener-Policy: same-origin;x=\"a\\nb\"\r\n", NULL, "https://a.test/", C_UN},
    {"R15 an open string", "Cross-Origin-Opener-Policy: same-origin;x=\"abc\r\n", NULL, "https://a.test/", C_UN},
    {"R16 an open byte sequence", "Cross-Origin-Opener-Policy: same-origin;x=:YQ==\r\n", NULL, "https://a.test/",
     C_UN},
    {"R17 a byte sequence's bad byte", "Cross-Origin-Opener-Policy: same-origin;x=:Y*Q:\r\n", NULL, "https://a.test/",
     C_UN},
    {"R18 a boolean of 2", "Cross-Origin-Opener-Policy: same-origin;x=?2\r\n", NULL, "https://a.test/", C_UN},
    {"R19 a token parameter", "Cross-Origin-Opener-Policy: same-origin;x=*ab/c:d\r\n", NULL, "https://a.test/", C_SO},
    {"R20 a key's characters", "Cross-Origin-Opener-Policy: same-origin;*a_b-c.d*9=1\r\n", NULL, "https://a.test/",
     C_SO},
    {"R21 a key from a digit", "Cross-Origin-Opener-Policy: same-origin;9a=1\r\n", NULL, "https://a.test/", C_UN},
    {"R22 a display string, RFC 9651's", "Cross-Origin-Opener-Policy: same-origin;x=%\"a%c3%a9\"\r\n", NULL,
     "https://a.test/", C_SO},
    {"R22 a display string's uppercase escape", "Cross-Origin-Opener-Policy: same-origin;x=%\"a%C3\"\r\n", NULL,
     "https://a.test/", C_UN},
    {"R22 a display string's short escape", "Cross-Origin-Opener-Policy: same-origin;x=%\"a%c\"\r\n", NULL,
     "https://a.test/", C_UN},
    {"R22 a display string with no quote", "Cross-Origin-Opener-Policy: same-origin;x=%a\r\n", NULL,
     "https://a.test/", C_UN},
    {"R23 a tab is no space", "Cross-Origin-Opener-Policy: same-origin\t;x\r\n", NULL, "https://a.test/", C_UN},
    {"R23 a tab after a semicolon", "Cross-Origin-Opener-Policy: same-origin;\tx\r\n", NULL, "https://a.test/", C_UN},
    {"R24 a byte past ASCII in a string", "Cross-Origin-Opener-Policy: same-origin;x=\"\xc3\xa9\"\r\n", NULL,
     "https://a.test/", C_UN},
    // Lines not read.
    {"U1 a line too long to read", "", "Cross-Origin-Opener-Policy\r\n", "https://a.test/", C_UN},
    {"U2 a line too long beside one read", "Cross-Origin-Opener-Policy: same-origin\r\n",
     "Cross-Origin-Opener-Policy\r\n", "https://a.test/", C_UN},
    {"U3 another name too long", "Cross-Origin-Opener-Policy: same-origin\r\n", "X-Frame-Options\r\n",
     "https://a.test/", C_SO},
    {"U4 a block cut inside a line", "Cross-Origin-Opener-Policy: same-origin\r\nX-A", NULL, "https://a.test/", C_UN},
};

static void parse_rows(void)
{
    for (size_t i = 0; i < sizeof(kParse) / sizeof(kParse[0]); i++) {
        const ParseRow *r = &kParse[i];
        way_response_t resp = {200, r->block, strlen(r->block), r->omitted, r->omitted ? strlen(r->omitted) : 0};
        way_coop_t got = way_coop_of(&resp, r->url);
        char detail[160];
        snprintf(detail, sizeof(detail), "%s, want %s", way_coop_name(got), way_coop_name(r->want));
        expect(r->id, got == r->want, detail);
    }
    expect("P5 no response", way_coop_of(NULL, "https://a.test/") == C_UN, NULL);
    way_response_t resp = {200, "Cross-Origin-Opener-Policy: same-origin\r\n", 40, NULL, 0};
    expect("P6 no address", way_coop_of(&resp, NULL) == C_UN, NULL);
}

// ── Lines heard one at a time ───────────────────────────────────────────

// Each parse row heard line by line, as a load hears a head, must be judged
// as its block is; the rows whose block is cut inside a line have no lines
// to hear, and are left out.
static void heard_rows(void)
{
    for (size_t i = 0; i < sizeof(kParse) / sizeof(kParse[0]); i++) {
        const ParseRow *r = &kParse[i];
        size_t len = strlen(r->block);
        if (len >= 2 && strcmp(r->block + len - 2, "\r\n") != 0)
            continue;
        way_coop_heard_t heard;
        memset(&heard, 0, sizeof(heard));
        way_response_t resp = {200, r->block, len, NULL, 0};
        size_t at = 0;
        way_header_t h;
        while (way_header_next(resp.headers, resp.headers_len, &at, &h))
            way_coop_hear(&heard, h.name, h.name_len, h.value, h.value_len);
        const char *s = r->omitted;
        while (s != NULL && *s != '\0') {
            const char *end = strstr(s, "\r\n");
            way_coop_hear(&heard, s, (size_t)(end - s), NULL, 0);
            s = end + 2;
        }
        char name[160];
        snprintf(name, sizeof(name), "heard: %s", r->id);
        expect(name, way_coop_of_heard(&heard, r->url) == r->want, NULL);
    }
    way_coop_heard_t heard = {0};
    char longer[WAY_COOP_VALUE_MAX + 1];
    memset(longer, 'a', sizeof(longer));
    memcpy(longer, "same-origin;x=\"", 15);
    longer[sizeof(longer) - 1] = '"';
    way_coop_hear(&heard, "Cross-Origin-Opener-Policy", 26, longer, sizeof(longer));
    expect("heard: a value past the room is unread", way_coop_of_heard(&heard, "https://a.test/") == C_UN, NULL);
    memset(&heard, 0, sizeof(heard));
    longer[sizeof(longer) - 2] = '"';
    way_coop_hear(&heard, "Cross-Origin-Opener-Policy", 26, longer, sizeof(longer) - 1);
    expect("heard: a value that just fits is read", way_coop_of_heard(&heard, "https://a.test/") == C_SO, NULL);
    expect("heard: nothing heard", way_coop_of_heard(NULL, "https://a.test/") == C_UN, NULL);
}

// ── Names ───────────────────────────────────────────────────────────────

static void names(void)
{
    expect("names: unsafe-none", strcmp(way_coop_name(C_UN), "unsafe-none") == 0, NULL);
    expect("names: same-origin-allow-popups", strcmp(way_coop_name(C_SOAP), "same-origin-allow-popups") == 0, NULL);
    expect("names: same-origin", strcmp(way_coop_name(C_SO), "same-origin") == 0, NULL);
    expect("names: noopener-allow-popups", strcmp(way_coop_name(C_NAP), "noopener-allow-popups") == 0, NULL);
    expect("names: past the four", strcmp(way_coop_name(WAY_COOPS), "?") == 0, NULL);
}

// ── The first document ──────────────────────────────────────────────────

static void initial(void)
{
    way_origin_t a, a2, b, opq;
    way_origin_of("https://a.test/x", 0, &a);
    way_origin_of("https://a.test/y", 0, &a2);
    way_origin_of("https://b.test/", 0, &b);
    way_origin_of("data:text/html,x", 7, &opq);
    for (int c = 0; c < WAY_COOPS; c++) {
        char name[96];
        snprintf(name, sizeof(name), "I1 a top-level creator passes %s on", way_coop_name((way_coop_t)c));
        expect(name, way_coop_initial((way_coop_t)c, &a, &a2) == (way_coop_t)c, NULL);
        snprintf(name, sizeof(name), "I2 a cross-origin frame passes none of %s", way_coop_name((way_coop_t)c));
        expect(name, way_coop_initial((way_coop_t)c, &b, &a) == C_UN, NULL);
    }
    expect("I3 an opaque creator under a tuple top", way_coop_initial(C_SO, &opq, &a) == C_UN, NULL);
    expect("I4 an opaque creator that is its top", way_coop_initial(C_SO, &opq, &opq) == C_SO, NULL);
    expect("I5 no creator", way_coop_initial(C_SO, NULL, &a) == C_UN, NULL);
    expect("I6 a value past the four", way_coop_initial(WAY_COOPS, &a, &a) == C_UN, NULL);
}

// ── The check, HTML's steps ─────────────────────────────────────────────

typedef struct {
    const char *id;
    bool blank;
    way_coop_t doc;
    const char *doc_origin;
    way_coop_t resp;
    const char *resp_origin;
    bool want;
} CheckRow;

static const CheckRow kCheck[] = {
    // The popup variant, step by step.
    {"K1 popup: noopener-allow-popups always switches", true, C_UN, "https://a.test/", C_NAP, "https://a.test/", true},
    {"K1 popup: noopener-allow-popups always switches", true, C_NAP, "https://a.test/", C_NAP, "https://a.test/", true},
    {"K2 popup: allow-popups keeps an unsafe-none page", true, C_SOAP, "https://a.test/", C_UN, "https://b.test/", false},
    {"K2 popup: noopener-allow-popups keeps an unsafe-none page", true, C_NAP, "https://a.test/", C_UN,
     "https://b.test/", false},
    {"K3 popup: same-origin does not keep an unsafe-none page", true, C_SO, "https://a.test/", C_UN, "https://a.test/",
     true},
    {"K4 popup: matching values stay", true, C_SO, "https://a.test/", C_SO, "https://a.test/", false},
    {"K5 popup: otherwise a switch", true, C_UN, "https://a.test/", C_SOAP, "https://a.test/", true},
    // The ordinary variant: the same document and response, not a popup's
    // first, switch where the popup variant does not.
    {"K6 ordinary: no allow-popups exception", false, C_SOAP, "https://a.test/", C_UN, "https://b.test/", true},
    {"K7 ordinary: no noopener-allow-popups rule", false, C_NAP, "https://a.test/", C_NAP, "https://a.test/", false},
    // Matching.
    {"M1 both unsafe-none, any origins", false, C_UN, "https://a.test/", C_UN, "https://b.test/", false},
    {"M2 one unsafe-none", false, C_UN, "https://a.test/", C_SO, "https://a.test/", true},
    {"M3 the same value, the same origin", false, C_SOAP, "https://a.test/", C_SOAP, "https://a.test/", false},
    {"M4 the same value, another origin", false, C_SOAP, "https://a.test/", C_SOAP, "https://b.test/", true},
    {"M5 the same value, another port", false, C_SO, "https://a.test/", C_SO, "https://a.test:8443/", true},
    {"M6 two values, one origin", false, C_SO, "https://a.test/", C_SOAP, "https://a.test/", true},
};

static void check_rows(void)
{
    for (size_t i = 0; i < sizeof(kCheck) / sizeof(kCheck[0]); i++) {
        const CheckRow *r = &kCheck[i];
        way_coop_doc_t doc = {.coop = r->doc, .initial_blank = r->blank};
        way_origin_of(r->doc_origin, 0, &doc.origin);
        way_origin_t from;
        way_origin_of(r->resp_origin, 0, &from);
        expect(r->id, way_coop_switch(&doc, r->resp, &from) == r->want, NULL);
    }
    way_origin_t a;
    way_origin_of("https://a.test/", 0, &a);
    way_coop_doc_t doc = {.coop = C_SO, .origin = a};
    expect("K8 no document", !way_coop_switch(NULL, C_SO, &a), NULL);
    expect("K9 no origin", !way_coop_switch(&doc, C_UN, NULL), NULL);
}

// ── The capture ─────────────────────────────────────────────────────────

typedef struct {
    way_coop_t opener;
    bool later;         // through a page with no policy on the opener's origin first
    way_coop_t resp;
    bool cross;         // the response on another origin than the opener's
    bool chrome, firefox;
} CaptureRow;

// Opener at http://127.0.0.1:8751, the other origin http://localhost:8752,
// both potentially trustworthy, so each policy was read.
static const CaptureRow kCapture[] = {
#include "test_opener_policy_capture.inc"
};

// Whether the link was cut: the first navigation from the blank document
// the opener's policy began (way_coop_initial), and for a later one the
// second navigation, from a policy-less page on the opener's origin.
static bool cut(way_coop_t opener, bool later, way_coop_t resp, bool cross, bool firefox)
{
    if (firefox) {
        // Firefox 161 does not know noopener-allow-popups: unsafe-none.
        opener = opener == C_NAP ? C_UN : opener;
        resp = resp == C_NAP ? C_UN : resp;
    }
    way_origin_t mine, other;
    way_origin_of("http://127.0.0.1:8751/", 0, &mine);
    way_origin_of("http://localhost:8752/", 0, &other);
    way_coop_doc_t doc = {.coop = way_coop_initial(opener, &mine, &mine), .origin = mine, .initial_blank = true};
    if (!later)
        return way_coop_switch(&doc, resp, cross ? &other : &mine);
    if (way_coop_switch(&doc, C_UN, &mine))
        return true;
    way_coop_doc_t page = {.coop = C_UN, .origin = mine};
    return way_coop_switch(&page, resp, cross ? &other : &mine);
}

static void capture_rows(void)
{
    size_t n = sizeof(kCapture) / sizeof(kCapture[0]), differ = 0;
    expect("capture: every case", n == 64, NULL);
    for (size_t i = 0; i < n; i++) {
        const CaptureRow *r = &kCapture[i];
        char name[160];
        snprintf(name, sizeof(name), "capture: Chrome 159, %s opens %s %s on %s", way_coop_name(r->opener),
                 r->later ? "later" : "first", way_coop_name(r->resp), r->cross ? "another origin" : "its own");
        expect(name, cut(r->opener, r->later, r->resp, r->cross, false) == r->chrome, NULL);
        snprintf(name, sizeof(name), "capture: Firefox 161, %s opens %s %s on %s", way_coop_name(r->opener),
                 r->later ? "later" : "first", way_coop_name(r->resp), r->cross ? "another origin" : "its own");
        expect(name, cut(r->opener, r->later, r->resp, r->cross, true) == r->firefox, NULL);
        differ += r->chrome != r->firefox;
    }
    expect("capture: the browsers differ in the 12 noopener-allow-popups cases", differ == 12, NULL);
}

// ── The second capture ──────────────────────────────────────────────────

typedef struct {
    const char *what;
    bool first;         // from the initial blank of an opener with `from`, else a page with `from`
    way_coop_t from, resp;
    bool cross;
    bool body;          // any of the body arrived after the head
    bool chrome, firefox;
} LaterRow;

static const LaterRow kLater[] = {
#include "test_opener_policy_capture_later.inc"
};

// Whether the link was cut. yonder takes the switch when the head is
// taken, as Chrome does; Firefox 161 reads noopener-allow-popups as
// unsafe-none and keeps the link when no byte of the body follows.
static bool later_cut(const LaterRow *r, bool firefox)
{
    way_coop_t from = r->from, resp = r->resp;
    if (firefox) {
        if (!r->body)
            return false;
        from = from == C_NAP ? C_UN : from;
        resp = resp == C_NAP ? C_UN : resp;
    }
    way_origin_t mine, other;
    way_origin_of("http://127.0.0.1:8751/", 0, &mine);
    way_origin_of("http://localhost:8752/", 0, &other);
    way_coop_doc_t doc = {.coop = r->first ? way_coop_initial(from, &mine, &mine) : from, .origin = mine,
                          .initial_blank = r->first};
    return way_coop_switch(&doc, resp, r->cross ? &other : &mine);
}

static void capture_later_rows(void)
{
    size_t n = sizeof(kLater) / sizeof(kLater[0]), differ = 0;
    expect("capture later: every case", n == 16, NULL);
    for (size_t i = 0; i < n; i++) {
        char name[160];
        snprintf(name, sizeof(name), "capture later: Chrome 159, %s", kLater[i].what);
        expect(name, later_cut(&kLater[i], false) == kLater[i].chrome, NULL);
        snprintf(name, sizeof(name), "capture later: Firefox 161, %s", kLater[i].what);
        expect(name, later_cut(&kLater[i], true) == kLater[i].firefox, NULL);
        differ += kLater[i].chrome != kLater[i].firefox;
    }
    expect("capture later: the browsers differ in the two head-only rows and D3", differ == 3, NULL);
}

// ── Fuzz ────────────────────────────────────────────────────────────────

static uint64_t rng = 0x9e3779b97f4a7c15u;

static uint32_t next(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)rng;
}

static void fuzz(int rounds)
{
    static const char kSeeds[][80] = {
        "Cross-Origin-Opener-Policy: same-origin; report-to=\"a\\\"b\"; x=:YQ==:; y=?1\r\n",
        "Cross-Origin-Opener-Policy: noopener-allow-popups;z=-12.345\r\n",
        "Cross-Origin-Opener-Policy: same-origin-allow-popups\r\nX: 1\r\n",
    };
    static const char kBytes[] = " ;=\"\\:?@%-.,*\t\r\nsameorigin19ZY/\x80\x01";
    for (int round = 0; round < rounds; round++) {
        const char *seed = kSeeds[next() % 3];
        size_t len = strlen(seed);
        char text[96];
        memcpy(text, seed, len);
        for (int k = next() % 4; k > 0; k--)
            text[next() % len] = kBytes[next() % (sizeof(kBytes) - 1)];
        size_t cut_at = next() % (len + 1);
        char *exact = malloc(cut_at != 0 ? cut_at : 1);
        memcpy(exact, text, cut_at);
        way_response_t resp = {200, exact, cut_at, NULL, 0};
        way_coop_t first = way_coop_of(&resp, "https://a.test/");
        expect("fuzz: the same answer twice", way_coop_of(&resp, "https://a.test/") == first, NULL);
        expect("fuzz: one of the four", (unsigned)first < WAY_COOPS, NULL);
        free(exact);
    }
}

int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 20000;
    names();
    parse_rows();
    heard_rows();
    initial();
    check_rows();
    capture_rows();
    capture_later_rows();
    fuzz(rounds);
    printf("opener policy: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
