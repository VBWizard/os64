// test_way_sandbox_host.c — the sandbox word (way/sandbox.h) on the host,
// under the sanitizers.
//
// Every token alone, against the bits HTML § 7.1.5 says it lifts; the
// tokens that interact (top navigation's two, scripts and automatic
// features, the custom-protocols flag's lifters: HTML's three, of which
// Chrome knows two, and the by-user-activation token, which is not one);
// the split (each of
// HTML's five whitespace characters splits, a vertical tab, U+00A0 and a
// comma do not); case; whole-token matching (a prefix or a suffix of a real
// token lifts nothing); duplicates; a very long value; NULL and ""; a
// value read no further than its length; the union. Each attribute value
// is parsed from a buffer of exactly its own length, so a read past it is
// ASan's. The token rows match Chrome 159's capture (chrome_f33a.txt's parse and
// idl rows). Then a response's Content-Security-Policy sandbox
// (way_csp_sandbox_hear) and the one maker of a document's word
// (way_sandbox_document).

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "way/sandbox.h"

static int checks, failures;

static void expect(const char *name, bool ok)
{
    checks++;
    if (!ok) {
        failures++;
        fprintf(stderr, "FAIL: %s\n", name);
    }
}

// The value copied into a buffer of exactly its length (no terminator).
static uint32_t parse(const char *value)
{
    size_t length = strlen(value);
    char *exact = malloc(length != 0 ? length : 1);
    memcpy(exact, value, length);
    uint32_t word = way_sandbox_parse(exact, length);
    free(exact);
    return word;
}

static uint32_t token(const char *name)
{
    size_t length = strlen(name);
    char *exact = malloc(length != 0 ? length : 1);
    memcpy(exact, name, length);
    uint32_t lifts = way_sandbox_token(exact, length);
    free(exact);
    return lifts;
}

#define ALL WAY_SANDBOX_ALL

static const struct {
    const char *name;
    uint32_t lifts;
} kTokens[] = {
    {"allow-downloads", WAY_SANDBOX_DOWNLOADS},
    {"allow-forms", WAY_SANDBOX_FORMS},
    {"allow-modals", WAY_SANDBOX_MODALS},
    {"allow-orientation-lock", WAY_SANDBOX_ORIENTATION},
    {"allow-pointer-lock", WAY_SANDBOX_POINTER_LOCK},
    {"allow-popups", WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_CUSTOM_PROTOCOLS},
    {"allow-popups-to-escape-sandbox", WAY_SANDBOX_PROPAGATES},
    {"allow-presentation", WAY_SANDBOX_PRESENTATION},
    {"allow-same-origin", WAY_SANDBOX_ORIGIN},
    {"allow-scripts", WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC},
    {"allow-top-navigation", WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER | WAY_SANDBOX_CUSTOM_PROTOCOLS},
    {"allow-top-navigation-by-user-activation", WAY_SANDBOX_TOP_USER},
    {"allow-storage-access-by-user-activation", WAY_SANDBOX_STORAGE_ACCESS},
    {"allow-same-site-none-cookies", WAY_SANDBOX_SAME_SITE_NONE},
};

// ── A response's Content-Security-Policy sandbox ────────────────────────
//
// way_csp_sandbox_hear, each name and value from a buffer of exactly its
// own length. The rows are Chrome 159's (f319 captures: rep1's f_two,
// f_comma, f_dup, f_dup2, f_other2, f_ro, f_case, f_tab, f_empty; rep5's
// and rep6's parser edges).

static uint32_t hear(uint32_t word, const char *name, const char *value)
{
    size_t nl = strlen(name);
    char *n = malloc(nl != 0 ? nl : 1);
    memcpy(n, name, nl);
    char *v = NULL;
    size_t vl = value != NULL ? strlen(value) : 0;
    if (value != NULL) {
        v = malloc(vl != 0 ? vl : 1);
        memcpy(v, value, vl);
    }
    uint32_t got = way_csp_sandbox_hear(word, n, nl, v, vl);
    free(v);
    free(n);
    return got;
}

static uint32_t csp(const char *value)
{
    return hear(0, "Content-Security-Policy", value);
}

#define SA (ALL & ~(WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC))
#define SAS (SA & ~WAY_SANDBOX_ORIGIN)

static void csp_cases(void)
{
    expect("csp: sandbox allow-scripts", csp("sandbox allow-scripts") == SA);
    expect("csp: sandbox alone is the whole word", csp("sandbox") == ALL);
    expect("csp: no sandbox directive is nothing", csp("img-src *; script-src 'self'") == 0);
    expect("csp: other directives beside it change nothing", csp("img-src *; sandbox allow-scripts") == SA);
    expect("csp: an empty value is nothing", csp("") == 0);

    // The header's name: exact, case-insensitive.
    expect("csp: the name's case does not matter",
           hear(0, "content-security-policy", "sandbox allow-scripts") == SA &&
           hear(0, "CONTENT-SECURITY-POLICY", "sandbox allow-scripts") == SA);
    expect("csp: Report-Only is another header",
           hear(0, "Content-Security-Policy-Report-Only", "sandbox allow-scripts") == 0);
    expect("csp: a name longer by one is another header",
           hear(0, "Content-Security-Policy2", "sandbox allow-scripts") == 0);
    expect("csp: a name shorter by one is another header",
           hear(0, "Content-Security-Polic", "sandbox allow-scripts") == 0);
    expect("csp: another header's value is not read", hear(0, "X-Frame-Options", "sandbox") == 0);
    expect("csp: another header leaves the word alone", hear(SA, "X-Frame-Options", "sandbox") == SA);
    expect("csp: no name", way_csp_sandbox_hear(SA, NULL, 0, "sandbox", 7) == SA);

    // A line the reader could not keep is closed.
    expect("csp: an unread line is the whole word", hear(0, "Content-Security-Policy", NULL) == ALL);
    expect("csp: an unread Report-Only line is nothing", hear(0, "Content-Security-Policy-Report-Only", NULL) == 0);

    // The directive's name: whole, case-insensitive.
    expect("csp: the directive's case does not matter", csp("SANDBOX allow-scripts") == SA);
    expect("csp: tokens through the attribute's parser",
           csp("sandbox ALLOW-SCRIPTS Allow-Same-Origin") == SAS);
    expect("csp: sandboxed is not the directive", csp("sandboxed allow-scripts") == 0);
    expect("csp: sandbox-x is not the directive", csp("sandbox-x allow-scripts") == 0);
    expect("csp: sandbo is not the directive", csp("sandbo allow-scripts") == 0);
    expect("csp: a directive whose name only ends in sandbox", csp("xsandbox allow-scripts") == 0);

    // Whitespace and empty pieces.
    expect("csp: a tab ends the directive's name", csp("sandbox\tallow-scripts") == SA);
    expect("csp: tabs around it", csp("\tsandbox\tallow-scripts\t") == SA);
    expect("csp: leading and trailing spaces", csp("   sandbox allow-scripts   ") == SA);
    expect("csp: empty directives are skipped", csp(";;sandbox allow-scripts;") == SA);
    expect("csp: empty policies are skipped", csp(" , ,sandbox allow-scripts, ") == SA);
    expect("csp: the value ends at the semicolon", csp("sandbox allow-scripts;allow-same-origin") == SA);
    expect("csp: the value ends at the comma", csp("sandbox allow-scripts,allow-same-origin") == SA);
    expect("csp: a bare sandbox before a semicolon", csp("sandbox;img-src *") == ALL);

    // First directive in a policy; every policy counts.
    expect("csp: the first sandbox in a policy is read", csp("sandbox allow-scripts allow-same-origin; sandbox allow-scripts") == SAS);
    expect("csp: the first, the other way round", csp("sandbox allow-scripts; sandbox allow-scripts allow-same-origin") == SA);
    expect("csp: a repeat after a bare sandbox is not read", csp("sandbox; sandbox allow-scripts") == ALL);
    expect("csp: a comma starts a policy whose own first counts",
           csp("sandbox allow-scripts allow-same-origin, sandbox allow-scripts") == SA);
    expect("csp: policies are unioned whatever their order",
           csp("sandbox allow-scripts, sandbox allow-scripts allow-same-origin") == SA);
    expect("csp: one policy without it changes nothing", csp("img-src *, sandbox allow-scripts allow-same-origin") == SAS);

    // Lines are unioned by the caller's fold.
    uint32_t w = hear(0, "Content-Security-Policy", "sandbox allow-scripts allow-same-origin");
    w = hear(w, "Content-Security-Policy", "sandbox allow-scripts");
    expect("csp: two lines are unioned", w == SA);
    w = 0;
    for (int i = 0; i < 100; i++)
        w = hear(w, "Content-Security-Policy", "sandbox allow-scripts allow-same-origin");
    w = hear(w, "Content-Security-Policy", "sandbox allow-scripts");
    expect("csp: a hundred lines and one", w == SA);
    expect("csp: a line without it keeps the word", hear(SA, "Content-Security-Policy", "img-src *") == SA);

    // A long value: the directive after 2,000 unknown tokens.
    size_t cap = 16 + 2000 * 6 + 16;
    char *line = malloc(cap);
    size_t n = 0;
    memcpy(line + n, "sandbox ", 8);
    n += 8;
    for (int i = 0; i < 2000; i++) {
        memcpy(line + n, "x-yz ", 5);
        n += 5;
    }
    memcpy(line + n, "allow-scripts", 13);
    n += 13;
    expect("csp: a long line", way_csp_sandbox_hear(0, "Content-Security-Policy", 23, line, n) == SA);
    // The length bounds the read.
    expect("csp: a value is read no further than its length",
           way_csp_sandbox_hear(0, "Content-Security-Policy", 23, "sandbox allow-scripts", 7) == ALL);
    free(line);

    // The one maker.
    expect("document: a top with no response word is unsandboxed", way_sandbox_document(0, NULL, 0, 0) == 0);
    expect("document: a top takes its response's word", way_sandbox_document(0, NULL, 0, SA) == SA);
    expect("document: the attribute and the response, the stricter per flag",
           way_sandbox_document(0, "allow-scripts allow-same-origin", 31, SA) == SA);
    expect("document: the response cannot grant what the attribute refuses",
           way_sandbox_document(0, "allow-scripts", 13, SAS) == SA);
    expect("document: the holder's word stays", way_sandbox_document(SA, NULL, 0, SAS) == SA);
    expect("document: the holder and the attribute alone",
           way_sandbox_document(0, "allow-forms", 11, 0) == (ALL & ~WAY_SANDBOX_FORMS));
}

int main(void)
{
    char name[128];

    // No attribute, an empty one, and one of whitespace alone.
    expect("no attribute is no sandbox", way_sandbox_parse(NULL, 0) == 0);
    expect("no attribute is no sandbox, whatever the length", way_sandbox_parse(NULL, 9) == 0);
    expect("an empty attribute refuses everything", parse("") == ALL);
    expect("whitespace alone refuses everything", parse(" \t\n\f\r ") == ALL);
    expect("every flag is a bit of the word", ALL == 0x7FFFF);

    // Each token alone lifts its bits and no other.
    for (size_t i = 0; i < sizeof(kTokens) / sizeof(kTokens[0]); i++) {
        snprintf(name, sizeof(name), "%s lifts its flags", kTokens[i].name);
        expect(name, token(kTokens[i].name) == kTokens[i].lifts);
        snprintf(name, sizeof(name), "%s alone refuses the rest", kTokens[i].name);
        expect(name, parse(kTokens[i].name) == (ALL & ~kTokens[i].lifts));
    }

    // Flags no token lifts.
    uint32_t all_tokens = 0;
    for (size_t i = 0; i < sizeof(kTokens) / sizeof(kTokens[0]); i++)
        all_tokens |= kTokens[i].lifts;
    expect("navigation, plugins and document.domain are never lifted",
           (ALL & ~all_tokens) == (WAY_SANDBOX_NAVIGATION | WAY_SANDBOX_PLUGINS | WAY_SANDBOX_DOMAIN));

    // Tokens Chrome 159 does not know lift nothing.
    expect("allow-top-navigation-to-custom-protocols is not Chrome's",
           token("allow-top-navigation-to-custom-protocols") == 0 &&
           parse("allow-top-navigation-to-custom-protocols") == ALL);
    expect("allow-downloads-without-user-activation is not Chrome's",
           token("allow-downloads-without-user-activation") == 0);
    expect("an unknown token lifts nothing", parse("allow-bogus") == ALL);
    expect("an unknown token beside a real one",
           parse("allow-bogus allow-same-origin") == (ALL & ~WAY_SANDBOX_ORIGIN));

    // Tokens that interact.
    expect("scripts lift automatic features with them",
           (parse("allow-scripts") & (WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC)) == 0);
    expect("allow-top-navigation-by-user-activation alone keeps the top flag without activation",
           (parse("allow-top-navigation-by-user-activation") & WAY_SANDBOX_TOP) != 0 &&
           (parse("allow-top-navigation-by-user-activation") & WAY_SANDBOX_TOP_USER) == 0);
    expect("both top-navigation tokens lift both flags",
           (parse("allow-top-navigation allow-top-navigation-by-user-activation") &
            (WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER)) == 0);
    expect("allow-top-navigation alone lifts both",
           (parse("allow-top-navigation") & (WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER)) == 0);
    expect("neither top token keeps both flags",
           (parse("allow-scripts") & (WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER)) ==
               (WAY_SANDBOX_TOP | WAY_SANDBOX_TOP_USER));
    expect("allow-popups lifts custom protocols", (parse("allow-popups") & WAY_SANDBOX_CUSTOM_PROTOCOLS) == 0);
    expect("allow-top-navigation lifts custom protocols",
           (parse("allow-top-navigation") & WAY_SANDBOX_CUSTOM_PROTOCOLS) == 0);
    expect("allow-top-navigation-by-user-activation keeps custom protocols",
           (parse("allow-top-navigation-by-user-activation") & WAY_SANDBOX_CUSTOM_PROTOCOLS) != 0);
    expect("allow-popups leaves the sandbox following a popup",
           (parse("allow-popups") & WAY_SANDBOX_PROPAGATES) != 0);
    expect("the two the probe captured together",
           parse("allow-same-origin allow-scripts") ==
               (ALL & ~(WAY_SANDBOX_ORIGIN | WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC)));

    // Case.
    expect("tokens match ASCII case-insensitively",
           parse("ALLOW-SAME-ORIGIN Allow-Scripts") == parse("allow-same-origin allow-scripts"));
    expect("supports() is case-insensitive", token("ALLOW-SCRIPTS") == token("allow-scripts"));

    // The split.
    const uint32_t both = ALL & ~(WAY_SANDBOX_ORIGIN | WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC);
    expect("a tab splits", parse("allow-same-origin\tallow-scripts") == both);
    expect("a line feed splits", parse("allow-same-origin\nallow-scripts") == both);
    expect("a form feed splits", parse("allow-same-origin\fallow-scripts") == both);
    expect("a carriage return splits", parse("allow-same-origin\rallow-scripts") == both);
    expect("a vertical tab does not", parse("allow-same-origin\vallow-scripts") == ALL);
    expect("U+00A0 does not", parse("allow-same-origin\xc2\xa0" "allow-scripts") == ALL);
    expect("a comma does not", parse("allow-same-origin,allow-scripts") == ALL);
    expect("leading and trailing whitespace", parse("   allow-scripts   ") == (ALL & ~(WAY_SANDBOX_SCRIPTS | WAY_SANDBOX_AUTOMATIC)));

    // Whole tokens only.
    expect("a prefix of a token lifts nothing", parse("allow-same-origi allow-script") == ALL);
    expect("a suffix added lifts nothing", parse("allow-same-originx allow-scriptsx") == ALL);
    expect("a token's tail alone lifts nothing", parse("same-origin") == ALL);
    expect("allow-popups is not allow-popups-to-escape-sandbox's prefix match",
           parse("allow-popups") == (ALL & ~(WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_CUSTOM_PROTOCOLS)));
    expect("an empty token", token("") == 0);
    expect("no token", way_sandbox_token(NULL, 0) == 0);

    // Duplicates.
    expect("a token twice", parse("allow-scripts allow-scripts allow-same-origin") == both);

    // A long value: 20,000 spaces, 2,000 unknown tokens, the two real ones.
    size_t cap = 20000 + 2000 * 8 + 64;
    char *long_value = malloc(cap);
    size_t n = 0;
    memset(long_value, ' ', 20000);
    n = 20000;
    memcpy(long_value + n, "allow-same-origin", 17);
    n += 17;
    for (int i = 0; i < 2000; i++) {
        memcpy(long_value + n, " allow-x", 8);
        n += 8;
    }
    memcpy(long_value + n, " allow-scripts", 14);
    n += 14;
    char *exact = malloc(n);
    memcpy(exact, long_value, n);
    expect("a very long value", way_sandbox_parse(exact, n) == both);
    free(exact);
    free(long_value);

    // The length bounds the read: what lies past it is not the value's.
    const char *longer = "allow-forms allow-scripts";
    expect("a value is read no further than its length", way_sandbox_parse(longer, 11) == (ALL & ~WAY_SANDBOX_FORMS));
    expect("a token cut by the length is that much of a token", way_sandbox_parse(longer, 9) == ALL);

    // The union.
    uint32_t frame = parse("allow-scripts allow-same-origin");
    uint32_t parent = parse("allow-scripts allow-forms");
    expect("a document is refused what its frame or its parent is",
           way_sandbox_union(frame, parent) == (frame | parent) &&
           (way_sandbox_union(frame, parent) & WAY_SANDBOX_ORIGIN) != 0 &&
           (way_sandbox_union(frame, parent) & WAY_SANDBOX_FORMS) != 0);
    expect("no sandbox under no sandbox is none", way_sandbox_union(0, 0) == 0);
    expect("the union with no sandbox is the word", way_sandbox_union(frame, 0) == frame);

    csp_cases();

    printf("way sandbox: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
