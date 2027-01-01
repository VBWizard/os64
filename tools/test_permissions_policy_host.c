// test_permissions_policy_host.c — libway's reading of the Permissions-Policy
// header's `unload` (way/permissions_policy.h) on the host, under the
// sanitizers.
//
// CAPTURED: header values each served by a page of ours to Chrome 159, and
// whether that page then heard `unload` as it was left. RULES: the grammar's
// other corners, the older header, a hearing's order, and an asker of
// another origin. Then a fuzz loop of cut and garbled values, each in a
// buffer of exactly its own length.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "way/permissions_policy.h"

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

static void expect(const char *name, bool ok)
{
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL %s\n", name);
    }
}

#define SELF "https://example.test:8795/page"
#define FAR "https://far.a.test:8795/"

static void hear(way_permissions_t *heard, const char *name, const char *value)
{
    if (value == NULL)
        return;
    // Its own length exactly, so a read past the value is a report.
    size_t len = strlen(value);
    char *exact = malloc(len != 0 ? len : 1);
    memcpy(exact, value, len);
    way_permissions_hear(heard, name, strlen(name), exact, len);
    free(exact);
}

static bool gives(const way_permissions_t *heard, const char *self, const char *asker)
{
    way_origin_t a, b;
    way_origin_of(self, 1, &a);
    way_origin_of(asker, 2, &b);
    return way_permissions_unload(heard, &a, self == asker ? &a : &b);
}

typedef struct {
    const char *name, *first, *second;
    bool allowed, refused;
} Row;

static const Row kCaptured[] = {
    {"no header", NULL, NULL, false, false},
    {"star", "unload=*", NULL, true, false},
    {"a list of self", "unload=(self)", NULL, true, false},
    {"the page's own origin", "unload=(\"https://example.test:8795\")", NULL, true, false},
    {"another origin", "unload=(\"https://far.a.test:8795\")", NULL, false, false},
    {"an empty list", "unload=()", NULL, false, false},
    {"self with no list", "unload=self", NULL, true, false},
    {"a list of star", "unload=(*)", NULL, true, false},
    {"two lines, the last allowing", "unload=()", "unload=*", true, false},
    {"two lines, the last refusing", "unload=*", "unload=()", false, false},
    {"twice in a line, the last refusing", "unload=*, unload=()", NULL, false, false},
    {"twice in a line, the last allowing", "unload=(), unload=*", NULL, true, false},
    {"a parameter", "unload=*;a=1", NULL, true, false},
    {"a capital key", "UNLOAD=*", NULL, false, true},
    {"words after the value", "unload=* junk", NULL, false, true},
    {"after another feature", "camera=(), unload=*", NULL, true, false},
    {"another feature's bad item", "camera, unload=*", NULL, true, false},
    {"a capital in another key", "unload=*, Camera=()", NULL, false, true},
    {"the key alone", "unload", NULL, false, false},
    {"star as a string", "unload=\"*\"", NULL, true, false},
    {"self as a string", "unload=(\"self\")", NULL, false, false},
    {"self in single quotes", "unload=('self')", NULL, false, true},
    {"a first label of any name", "unload=(\"https://*.test:8795\")", NULL, true, false},
    {"a path after the origin", "unload=(\"https://example.test:8795/x\")", NULL, true, false},
    {"the origin without its port", "unload=(\"https://example.test\")", NULL, false, false},
    {"another origin and self", "unload=(\"https://far.a.test:8795\" self)", NULL, true, false},
    {"a token that is no keyword", "unload=(none)", NULL, false, false},
    {"spaces round the equals", "unload = *", NULL, false, true},
    {"the older grammar", "unload *; camera *", NULL, false, true},
    {"self and star", "unload=(self *)", NULL, true, false},
    {"a number", "unload=1", NULL, false, false},
};

static const Row kRules[] = {
    {"an empty value", "", NULL, false, false},
    {"spaces and tabs round a comma", "camera=() \t,\t unload=*", NULL, true, false},
    {"spaces before and after the value", "  unload=*  ", NULL, true, false},
    {"a comma at the end", "unload=*,", NULL, false, true},
    {"a list not closed", "unload=(self", NULL, false, true},
    {"a list opened and nothing after it", "unload=(", NULL, false, true},
    {"the page's own origin as a token", "unload=(https://example.test:8795)", NULL, false, false},
    {"a list's items not parted", "unload=(self\"https://b.test\")", NULL, false, true},
    {"a string not closed", "unload=(\"https://example.test:8795)", NULL, false, true},
    {"spaces inside a list", "unload=(   self   )", NULL, true, false},
    {"a parameter on a list", "unload=(self);x=?1", NULL, true, false},
    {"a parameter on a list's item", "unload=(self;x=\"a,b\")", NULL, true, false},
    {"a comma inside another's string", "camera=(\"a,unload=()\"), unload=*", NULL, true, false},
    {"a parameter on a key alone", "camera;x, unload=*", NULL, true, false},
    {"a longer key", "unloader=*", NULL, false, false},
    {"a shorter key", "unloa=*", NULL, false, false},
    {"a good line does not mend a refused one", "UNLOAD=*", "unload=*", false, true},
    {"a refused line takes a good one", "unload=*", "unload=* junk", false, true},
    {"a line for another feature leaves it", "unload=*", "camera=()", true, false},
    {"the key alone after a good list", "unload=*, unload", NULL, false, false},
    {"the first label is a whole one", "unload=(\"https://*.ample.test:8795\")", NULL, false, false},
    {"the first label is at least one", "unload=(\"https://*.example.test:8795\")", NULL, false, false},
    {"a first label of any name, another port", "unload=(\"https://*.test\")", NULL, false, false},
    {"a first label of any name, another scheme", "unload=(\"http://*.test:8795\")", NULL, false, false},
    {"another scheme", "unload=(\"http://example.test:8795\")", NULL, false, false},
    {"a host with no scheme", "unload=(\"example.test:8795\")", NULL, false, false},
    {"two origins in one string are none", "unload=(\"https://b.test https://example.test:8795\")", NULL, false, false},
    {"a capital in the origin", "unload=(\"https://EXAMPLE.test:8795\")", NULL, true, false},
};

static void rows(const char *table, const Row *r, size_t n)
{
    char text[128];
    for (size_t i = 0; i < n; i++, r++) {
        way_permissions_t heard = {0};
        hear(&heard, i % 2 != 0 ? "Permissions-Policy" : "permissions-policy", r->first);
        hear(&heard, "Permissions-Policy", r->second);
        snprintf(text, sizeof(text), "%s: %s", table, r->name);
        expect(text, gives(&heard, SELF, SELF) == r->allowed);
        snprintf(text, sizeof(text), "%s: %s: the grammar's verdict", table, r->name);
        expect(text, heard.refused == r->refused);
    }
}

typedef struct {
    const char *name, *newer, *older;
    bool allowed;
} OldRow;

static const OldRow kOld[] = {
    {"captured: star", NULL, "unload *", true},
    {"self in quotes", NULL, "unload 'self'", true},
    {"self without quotes", NULL, "unload self", false},
    {"none", NULL, "unload 'none'", false},
    {"no origins is the document's own", NULL, "unload", true},
    {"the page's origin", NULL, "unload https://example.test:8795", true},
    {"another origin", NULL, "unload https://b.test", false},
    {"after another feature", NULL, "camera 'none'; unload *", true},
    {"after a comma", NULL, "camera 'none', unload *", true},
    {"another feature's origins", NULL, "unload 'none'; camera *", false},
    {"another feature first", NULL, "camera *; microphone *", false},
    {"any case, and spaces", NULL, " \t; UNLOAD   'SELF' ;", true},
    {"captured: twice, the first allowing", NULL, "unload *; unload 'none'", true},
    {"captured: twice, the first refusing", NULL, "unload 'none'; unload *", false},
    {"captured: twice by a comma, the first allowing", NULL, "unload *, unload 'none'", true},
    {"captured: twice by a comma, the first refusing", NULL, "unload 'none', unload *", false},
    {"the newer header is asked first", "unload=()", "unload *", false},
    {"the newer header of other features", "camera=()", "unload *", true},
    {"the newer header refused", "unload=() junk", "unload *", true},
};

static void old_rows(void)
{
    for (size_t i = 0; i < sizeof(kOld) / sizeof(kOld[0]); i++) {
        way_permissions_t heard = {0};
        hear(&heard, "Feature-Policy", kOld[i].older);
        hear(&heard, "Permissions-Policy", kOld[i].newer);
        char text[128];
        snprintf(text, sizeof(text), "older header: %s", kOld[i].name);
        expect(text, gives(&heard, SELF, SELF) == kOld[i].allowed);
    }
}

static void other_rules(void)
{
    way_permissions_t heard = {0};
    hear(&heard, "Permissions-Policies", "unload=*");
    hear(&heard, "X-Permissions-Policy", "unload=*");
    expect("another header's name", !gives(&heard, SELF, SELF));

    hear(&heard, "Permissions-Policy", "unload=(self)");
    expect("self is not another origin", !gives(&heard, SELF, FAR));
    hear(&heard, "Permissions-Policy", "unload=(self \"https://far.a.test:8795\")");
    expect("an origin named", gives(&heard, SELF, FAR));
    hear(&heard, "Permissions-Policy", "unload=*");
    expect("star is every origin", gives(&heard, SELF, FAR));
    expect("star is an opaque origin too", gives(&heard, "data:text/html,a", "data:text/html,b"));

    way_permissions_hear(&heard, "permissions-policy", 18, NULL, 0);
    expect("a line too long to read refuses the header", heard.refused && !gives(&heard, SELF, SELF));

    heard = (way_permissions_t){0};
    hear(&heard, "Feature-Policy", "unload *");
    way_permissions_hear(&heard, "feature-policy", 14, NULL, 0);
    expect("and the older header", !gives(&heard, SELF, SELF));
    hear(&heard, "Feature-Policy", "unload *");
    expect("whatever a later line of it says", !gives(&heard, SELF, SELF));

    // Two lines of the older header, as captured: the first one's list.
    heard = (way_permissions_t){0};
    hear(&heard, "Feature-Policy", "unload *");
    hear(&heard, "Feature-Policy", "unload 'none'");
    expect("the older header's first line allowing", gives(&heard, SELF, SELF));
    heard = (way_permissions_t){0};
    hear(&heard, "Feature-Policy", "unload 'none'");
    hear(&heard, "Feature-Policy", "unload *");
    expect("the older header's first line refusing", !gives(&heard, SELF, SELF));

    // An opaque document is its own self and nobody else's.
    heard = (way_permissions_t){0};
    hear(&heard, "Permissions-Policy", "unload=(self)");
    const char *opaque = "data:text/html,a";
    expect("an opaque document's self", gives(&heard, opaque, opaque));
    expect("another opaque document", !gives(&heard, opaque, "data:text/html,b"));

    // Origins past the list's room are dropped, and the ones that fit kept.
    char many[1024] = "unload=(\"https://example.test:8795\"";
    for (int i = 0; i < 20; i++)
        snprintf(many + strlen(many), sizeof(many) - strlen(many), " \"https://host%02d.a.test\"", i);
    strcat(many, " \"https://far.a.test:8795\")");
    heard = (way_permissions_t){0};
    hear(&heard, "Permissions-Policy", many);
    expect("a long list keeps its first", !heard.refused && gives(&heard, SELF, SELF));
    expect("a long list drops its last", !gives(&heard, SELF, FAR));

    expect("nothing heard", !way_permissions_unload(NULL, NULL, NULL));
}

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
    static const char *const kSeeds[] = {
        "camera=(\"https://b.test\" self);x=1, unload=(self \"https://*.test:8795\")",
        "unload=(*), geolocation=?0, x=:YQ==:",
        "unload 'self' https://a.test; camera *",
    };
    static const char kBytes[] = " ;=\"\\:?@%-.,*()'\tunloadself19Z/\x80\x01";
    for (int round = 0; round < rounds; round++) {
        const char *seed = kSeeds[next() % 3];
        size_t len = strlen(seed);
        char text[128];
        memcpy(text, seed, len);
        for (int k = next() % 4; k > 0; k--)
            text[next() % len] = kBytes[next() % (sizeof(kBytes) - 1)];
        size_t cut = next() % (len + 1);
        text[cut] = '\0';
        way_permissions_t heard = {0}, again = {0};
        const char *name = next() % 2 != 0 ? "Permissions-Policy" : "Feature-Policy";
        hear(&heard, name, text);
        hear(&again, name, text);
        expect("fuzz: the same answer twice", gives(&heard, SELF, SELF) == gives(&again, SELF, SELF));
        expect("fuzz: the list's text ends", heard.unload.len <= WAY_ALLOWLIST_MAX &&
                                                 heard.old_unload.len <= WAY_ALLOWLIST_MAX);
    }
}

int main(int argc, char **argv)
{
    rows("captured", kCaptured, sizeof(kCaptured) / sizeof(kCaptured[0]));
    rows("rules", kRules, sizeof(kRules) / sizeof(kRules[0]));
    old_rows();
    other_rules();
    fuzz(argc > 1 ? atoi(argv[1]) : 20000);
    printf("permissions policy: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
