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
// value read no further than its length; the union. Each value is parsed
// from a buffer of exactly its own length, so a read past it is ASan's.
// The token rows match Chrome 159's capture (chrome_f33a.txt's parse and
// idl rows).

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

    printf("way sandbox: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
